// SPDX-License-Identifier: LGPL-2.1-or-later
//
// First Worker, the thread with its list of jobs. Then Work, whose functions each add one job. Inside a job, only the members that
// belong to the worker's thread may be used; the function that a job returns runs in the window's thread.
#include "work.hpp"

#include "describe.hpp"
#include "error.hpp"
#include "files.hpp"
#include "perf_report.hpp"
#include "step.hpp"
#include "stl.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>

namespace cad::gui {

void Worker::stop() {
    if (!thread_.joinable()) return;
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
        jobs_.clear();
    }
    wake_.notify_all();
    thread_.join();
}

void Worker::add(Job job) {
    ++waiting_;
    {
        const std::lock_guard lock(mutex_);
        jobs_.push_back(std::move(job));
    }
    wake_.notify_all();
}

void Worker::loop() {
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [&] { return stop_ || !jobs_.empty(); });
            if (stop_) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        After after = job();
        // Runs in the window's thread, and not at all if the window is gone by then.
        QMetaObject::invokeMethod(window_, [this, after = std::move(after)] {
            --waiting_;
            if (after) after();
        }, Qt::QueuedConnection);
    }
}

Work::Work(QObject *window, const std::filesystem::path &folder)
    : folder_(folder), journal_(folder / ("recovery-" + std::to_string(QCoreApplication::applicationPid()) + "-" + std::to_string(reinterpret_cast<std::uintptr_t>(this)) + ".jsonl")),
      lock_(std::make_unique<QLockFile>(QString::fromStdString(to_utf8(journal_) + ".lock"))), worker_(window) {
    lock_->setStaleLockTime(0); // stays valid as long as this program runs
    lock_->tryLock(0);
}

Work::~Work() {
    worker_.stop();
    session_.close_journal(); // a normal end
}

Outcome Work::replace(Session next, const std::filesystem::path &file, std::string saved, bool unsaved) {
    session_.close_journal();
    session_ = std::move(next);
    file_ = file, saved_ = std::move(saved);
    Outcome outcome;
    try {
        session_.start_journal(journal_, unsaved);
    } catch (const Error &error) { // work must go on without it
        outcome.warnings.push_back(std::string("Save often: after a crash, unsaved work would be lost. ") + error.what());
    }
    return outcome;
}

void Work::find_lost(std::function<void(const std::filesystem::path &, std::size_t)> reply) {
    worker_.add([this, reply = std::move(reply)]() -> Worker::After {
        std::filesystem::path found;
        std::size_t steps = 0;
        std::error_code ignored;
        std::vector<std::filesystem::path> files;
        for (const auto &entry : std::filesystem::directory_iterator(folder_, ignored))
            if (entry.path().extension() == ".jsonl" && to_utf8(entry.path().filename()).starts_with("recovery-") && entry.path() != journal_) files.push_back(entry.path());
        std::sort(files.begin(), files.end());
        for (const auto &file : files) {
            QLockFile lock(QString::fromStdString(to_utf8(file) + ".lock"));
            lock.setStaleLockTime(0);
            if (!lock.tryLock(0)) continue; // its window is still open
            try {
                const Journal::Content content = Journal::read(file);
                const std::size_t n = content.steps.size();
                if (n == 0 && !content.unsaved) std::filesystem::remove(file, ignored); // nothing was lost
                else if (found.empty()) found = file, steps = n;
            } catch (const std::exception &) { // damaged. It stays where it is, but there is nothing to offer
            }
        }
        return [reply, found, steps] { reply(found, steps); };
    });
}

void Work::recover(const std::filesystem::path &file, Reply reply) {
    change([this, file] {
        Outcome outcome;
        Session next = Session::recover(file, outcome.warnings);
        const Outcome started = replace(Session(next.document()), {}, content({}), true);
        outcome.warnings.insert(outcome.warnings.end(), started.warnings.begin(), started.warnings.end());
        std::error_code ignored;
        if (started.warnings.empty()) std::filesystem::remove(file, ignored); // the new journal holds everything
        return outcome;
    }, std::move(reply));
}

void Work::discard(const std::filesystem::path &file) {
    worker_.add([file]() -> Worker::After {
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
        return {};
    });
}

std::string Work::content(const Document &document) {
    Json json = to_json(document);
    json.erase("id"); // a new part gets a new one, which is no change
    return json.dump();
}

std::shared_ptr<const Snapshot> Work::snapshot(const Session &session, bool keep) {
    auto out = std::make_shared<Snapshot>();
    out->document = session.document();
    std::vector<Shown> next;
    const auto add = [&](Shown s) {
        const auto same = std::find_if(shown_.begin(), shown_.end(), [&](const Shown &o) {
            return o.name == s.name && o.mesh == s.mesh && static_cast<bool>(o.shape) == static_cast<bool>(s.shape) && (!s.shape || &o.shape.get() == &s.shape.get());
        });
        if (same != shown_.end()) s.ready = same->ready;
        else s.ready = s.mesh ? std::make_shared<const render::Ready>(s.name, *s.mesh) : std::make_shared<const render::Ready>(s.name, s.shape);
        out->bodies.push_back(s.ready);
        next.push_back(std::move(s));
    };
    for (const Body &b : out->document.bodies()) add({b.name, b.shape, nullptr, nullptr});
    for (const Feature &f : out->document.features)
        if (f.imported && f.imported->mesh) add({f.name, {}, f.imported->mesh, nullptr});
    if (keep) shown_ = std::move(next), out->checks = run_checks(out->document);
    out->file = file_;
    out->unsaved = content(out->document) != saved_;
    out->can_undo = session.undo_steps() > 0, out->can_redo = session.redo_steps() > 0;
    return out;
}

void Work::change(std::function<Outcome()> what, Reply reply) {
    ++newest_preview_;
    worker_.add([this, what = std::move(what), reply = std::move(reply)]() -> Worker::After {
        Answer answer;
        try {
            answer.outcome = what();
            if (!answer.outcome.ok) answer.problem = answer.outcome.message;
            answer.snapshot = snapshot(session_, true);
        } catch (const std::exception &error) {
            answer.problem = error.what();
        }
        return [reply, answer = std::move(answer)] { reply(answer); };
    });
}

void Work::start_new(Reply reply) {
    change([this] {
        return replace(Session(), {}, content({}));
    }, std::move(reply));
}

void Work::open(const std::filesystem::path &path, Reply reply) {
    change([this, path] {
        std::string ending = to_utf8(path.extension());
        std::transform(ending.begin(), ending.end(), ending.begin(), [](char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
        const bool foreign = ending == ".step" || ending == ".stp" || ending == ".stl";
        Session next = foreign ? Session() : Session(load(path));
        const std::string before = content(next.document());
        Outcome outcome;
        if (foreign) outcome = next.run({{"cmd", "import"}, {"file", to_utf8(path)}});
        if (!outcome.ok) return outcome; // the part that was open stays
        const Outcome started = replace(std::move(next), foreign ? std::filesystem::path() : path, before); // an imported file is not overwritten by "Save"
        outcome.warnings.insert(outcome.warnings.end(), started.warnings.begin(), started.warnings.end());
        return outcome;
    }, std::move(reply));
}

void Work::open_script(const std::string &commands, Reply reply) {
    change([this, commands] {
        const Json json = Json::parse(commands, nullptr, true, true);
        Session next;
        Outcome outcome = next.run_all(json.contains("commands") ? json["commands"] : json);
        if (!outcome.ok) return outcome;
        const std::string saved = content(next.document());
        const Outcome started = replace(Session(next.document()), {}, saved); // without anything to undo
        outcome.warnings.insert(outcome.warnings.end(), started.warnings.begin(), started.warnings.end());
        return outcome;
    }, std::move(reply));
}

void Work::save(const std::filesystem::path &path, Reply reply) {
    change([this, path] {
        cad::save(session_.document(), path);
        file_ = path, saved_ = content(session_.document());
        Outcome outcome;
        if (const std::string warning = session_.saved(); !warning.empty()) outcome.warnings.push_back(warning);
        return outcome;
    }, std::move(reply));
}

void Work::write_copy(const std::filesystem::path &path, Reply reply) {
    change([this, path] {
        const Document &document = session_.document();
        const ModelReport report = check_model(document);
        if (!report.sound) throw Error("The model has problems, so it was not exported: " + report.json["problems"][0].get<std::string>());
        std::string ending = to_utf8(path.extension());
        if (ending == ".stl" || ending == ".STL") io::export_stl(document.body(), path, {});
        else {
            const auto part = [&](const char *name) {
                const auto it = document.part.find(name);
                return it == document.part.end() ? std::string() : it->second;
            };
            io::StepInfo info{part("number"), part("title"), part("revision"), part("author")};
            if (info.number.empty()) info.number = to_utf8(path.stem());
            io::export_step(document.body(), path, info);
        }
        return Outcome();
    }, std::move(reply));
}

void Work::run(Json commands, Reply reply) {
    change([this, commands = std::move(commands)] { return commands.is_array() ? session_.run_all(commands) : session_.run(commands); }, std::move(reply));
}

void Work::measure(const std::vector<render::Picked> &items, std::function<void(const QString &)> reply) {
    worker_.add([this, items, reply = std::move(reply)]() -> Worker::After {
        QString words;
        try {
            const std::vector<Body> bodies = session_.document().bodies();
            const auto body = std::find_if(bodies.begin(), bodies.end(), [&](const Body &b) { return b.name == items[0].body; });
            const bool same = std::all_of(items.begin(), items.end(), [&](const render::Picked &p) { return p.body == items[0].body; });
            if (body == bodies.end()) return {};
            std::vector<std::string> names;
            for (const render::Picked &p : items) names.push_back(p.text());
            const Json m = measure_items(same ? body->shape : session_.document().body(), names);
            const auto number = [](const Json &v) { return QString::fromStdString(format(std::round(v.get<double>() * 1000) / 1000)); };
            if (items.size() == 1) {
                const Json &item = m["items"][0];
                const bool edge = items[0].kind == render::Picked::Kind::Edge;
                words = QString::fromStdString(edge ? item["kind"].get<std::string>() : items[0].text() + ", " + item["kind"].get<std::string>());
                if (!words.isEmpty()) words[0] = words[0].toUpper();
                if (item.contains("radius_mm")) words += ", diameter " + number(2 * item["radius_mm"].get<double>()) + " mm";
                if (item.contains("length_mm")) words += ", length " + number(item["length_mm"]) + " mm";
                if (item.contains("area_mm2")) words += ", area " + number(item["area_mm2"]) + " mm\u00b2";
                // An edge is known by its two faces. If several lie between them, they were measured together.
                if (!items[0].alone) words += " (all " + QString::number(item["pieces"].get<int>()) + " edges between these faces)";
            } else {
                if (m.contains("distance_mm")) words = "Distance " + number(m["distance_mm"]) + " mm";
                if (m.contains("angle_deg")) words += ", angle " + number(m["angle_deg"]) + "\u00b0";
                if (m.contains("spacing_mm")) words += ", spacing " + number(m["spacing_mm"]) + " mm";
            }
        } catch (const std::exception &error) {
            words = error.what();
        }
        return [reply, words] { reply(words); };
    });
}

void Work::costs(bool again, std::function<void(const std::vector<FeatureCost> &)> reply) {
    worker_.add([this, again, reply = std::move(reply)]() -> Worker::After {
        if (again) session_.time_features();
        return [reply, costs = feature_costs(session_.document())] { reply(costs); };
    });
}

void Work::save_times(const std::filesystem::path &path, std::function<void(const std::string &)> reply) {
    worker_.add([this, path, reply = std::move(reply)]() -> Worker::After {
        std::string problem;
        try {
            const std::string title = file_.empty() ? "New part" : to_utf8(file_.filename());
            write_safely(path, perf::to_html(perf::Recorder::instance().snapshot(), title, report_names(session_.document())), false);
        } catch (const std::exception &error) {
            problem = error.what();
        }
        return [reply, problem] { reply(problem); };
    });
}

void Work::preview(Json commands, Reply reply) {
    const int number = ++newest_preview_;
    worker_.add([this, number, commands = std::move(commands), reply = std::move(reply)]() -> Worker::After {
        if (number != newest_preview_) return {};
        Answer answer;
        try {
            Session copy(session_.document());
            answer.outcome = commands.is_array() ? copy.run_all(commands) : copy.run(commands);
            if (!answer.outcome.ok) answer.problem = answer.outcome.message;
            else if (number == newest_preview_) answer.snapshot = snapshot(copy, false);
        } catch (const std::exception &error) {
            answer.problem = error.what();
        }
        return [this, number, reply, answer = std::move(answer)] {
            if (number == newest_preview_) reply(answer);
        };
    });
}

} // namespace cad::gui
