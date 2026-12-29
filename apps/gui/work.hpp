// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Everything that can take time happens in threads of its own, so the window never waits. One thread owns the model. The window gets
// finished snapshots of it, which never change.
#pragma once
#include "session.hpp"
#include "view.hpp"

#include <QLockFile>
#include <QObject>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace cad::gui {

// Does one job after the other in its own thread. A job returns what has to happen in the window afterwards.
class Worker {
public:
    using After = std::function<void()>;
    using Job = std::function<After()>;
    explicit Worker(QObject *window) : window_(window), thread_([this] { loop(); }) {}
    ~Worker() { stop(); }
    void stop(); // after the job that is running. Jobs that wait are dropped
    void add(Job job);
    bool busy() const { return waiting_ > 0; }

private:
    void loop();
    QObject *window_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::atomic<int> waiting_ = 0;
    bool stop_ = false;
    std::thread thread_; // last, because it uses the others
};

struct Snapshot {
    Document document;
    std::vector<std::shared_ptr<const render::Ready>> bodies;
    std::vector<CheckResult> checks;
    std::filesystem::path file; // empty if it was never saved
    bool unsaved = false, can_undo = false, can_redo = false;
};
struct Answer {
    std::string problem; // empty if it worked
    Outcome outcome;
    std::shared_ptr<const Snapshot> snapshot; // null if nothing changed
};

// The open part.
class Work {
public:
    using Reply = std::function<void(const Answer &)>;
    // Every step is written to a file in this folder until the part is saved, so that nothing is lost if the program stops.
    Work(QObject *window, const std::filesystem::path &folder);
    ~Work();

    // Looks for work that another window could not save, because it stopped unexpectedly. "file" is empty if there is none.
    void find_lost(std::function<void(const std::filesystem::path &file, std::size_t steps)> reply);
    void recover(const std::filesystem::path &file, Reply reply);
    void discard(const std::filesystem::path &file);

    void start_new(Reply reply);
    void open(const std::filesystem::path &path, Reply reply); // a part, STEP or STL file
    void open_script(const std::string &commands, Reply reply);
    void save(const std::filesystem::path &path, Reply reply);
    void write_copy(const std::filesystem::path &path, Reply reply); // as STEP or STL, checked by reading it back
    void run(Json commands, Reply reply); // one undo step
    // What the model would look like after these commands. Only the newest request is answered.
    void preview(Json commands, Reply reply);
    // Says in words what one or two faces or edges measure, such as "Edge 100 mm".
    void measure(const std::vector<render::Picked> &items, std::function<void(const QString &)> reply);
    // What each feature costs. With "again", everything is calculated once more to find out.
    void costs(bool again, std::function<void(const std::vector<FeatureCost> &)> reply);
    void save_times(const std::filesystem::path &path, std::function<void(const std::string &problem)> reply); // as a page
    void forget_previews() { ++newest_preview_; }
    bool busy() const { return worker_.busy(); }

private:
    struct Shown {
        std::string name;
        geometry::Shape shape;
        std::shared_ptr<const geometry::Mesh> mesh;
        std::shared_ptr<const render::Ready> ready;
    };
    void change(std::function<Outcome()> what, Reply reply);
    Outcome replace(Session next, const std::filesystem::path &file, std::string saved, bool unsaved = false); // a warning if there is no protection against crashes
    std::shared_ptr<const Snapshot> snapshot(const Session &session, bool keep);
    static std::string content(const Document &document);

    // Only used in the worker's thread.
    std::filesystem::path folder_, journal_;
    std::unique_ptr<QLockFile> lock_; // shows other windows that the journal is in use
    Session session_;
    std::filesystem::path file_;
    std::string saved_ = content({});
    std::vector<Shown> shown_; // so that bodies that did not change don't need new triangles

    std::atomic<int> newest_preview_ = 0;
    Worker worker_; // last: it ends before the model goes
};

} // namespace cad::gui
