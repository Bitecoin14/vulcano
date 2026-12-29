#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""How well does an AI model use Vulcano? (feature AI-08). Uses only Python's standard library.

ai_eval.py run --program PATH/vulcano --model NAME [--url http://localhost:11434/v1] [--only TASK ...] [--out FOLDER] [--vision]
    Gives every task in tests/ai/tasks.json to a model on this computer, and judges the parts it makes. Works with every program that
    offers the usual chat interface, such as Ollama or the server of llama.cpp. Both are free. Nothing leaves this computer.
ai_eval.py claude --program PATH/vulcano [--model claude-sonnet-5-6] [--only TASK ...] [--repeat 3] [--out FOLDER]
    Gives the same tasks to Claude Code, which starts "vulcano mcp" itself, as it does for users. Needs Claude Code and a Claude plan,
    and uses up some of the plan's allowance. The tasks and the parts made for them are sent to Anthropic. Claude gets Vulcano's tools
    and no others, and works in an empty folder, so it can't find the solutions.
ai_eval.py selftest --program PATH/vulcano
    Checks the tasks and the judge without a model: good solutions must pass and wrong ones must not.
"""
import argparse
import concurrent.futures
import http.server
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import urllib.request

TASKS = pathlib.Path(__file__).resolve().parent.parent / "tests" / "ai" / "tasks.json"
META = {"io.modelcontextprotocol/protocolVersion": "2026-07-28", "io.modelcontextprotocol/clientCapabilities": {},
        "io.modelcontextprotocol/clientInfo": {"name": "ai_eval", "version": "1"}}


def arguments(folder, part=None):
    return ["mcp", *([str(part)] if part else []), "--allow", str(folder)]


class Server:
    """`vulcano mcp`, as an AI client uses it."""

    def __init__(self, program, folder):
        self.process = subprocess.Popen([str(program), *arguments(folder)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, encoding="utf-8")
        self.count = 0

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.process.stdin.close()
        try:
            self.process.wait(20)
        except subprocess.TimeoutExpired:
            self.process.kill()

    def ask(self, method, **params):
        self.count += 1
        self.process.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self.count, "method": method, "params": {"_meta": META, **params}}) + "\n")
        self.process.stdin.flush()
        line = self.process.stdout.readline()
        if not line:
            raise RuntimeError("vulcano ended unexpectedly")
        answer = json.loads(line)
        if "error" in answer:
            raise ValueError(answer["error"]["message"])
        return answer["result"]

    def call(self, tool, arguments):
        """Returns whether it worked, the text, and the pictures as Base64."""
        try:
            result = self.ask("tools/call", name=tool, arguments=arguments)
        except ValueError as error:  # no such tool
            return False, str(error), []
        parts = result["content"]
        return not result["isError"], parts[0]["text"], [p["data"] for p in parts if p["type"] == "image"]

    def must(self, tool, arguments):
        good, text, _ = self.call(tool, arguments)
        if not good:
            raise RuntimeError(f"{tool}: {text}")
        return json.loads(text)


def prepare(server, task):
    """Makes the files that a task talks about."""
    for name, commands in task.get("files", {}).items():
        server.must("apply_commands", {"commands": commands})
        server.must("export_file", {"file": name, "replace": True})
        server.must("new_model", {"discard_changes": True})


def judge(server, task):
    """Everything that is wrong with the open model, as a list of texts."""
    wrong = server.must("run_checks", {})["problems"] + compare(server, task)
    if "then" in task and not wrong:
        good, text, _ = server.call("apply_commands", {"commands": task["then"]["commands"]})
        wrong += [f"After {json.dumps(task['then']['commands'])}: {w}" for w in (compare(server, task["then"]) if good else [text])]
        if good:
            server.must("apply_commands", {"commands": [{"cmd": "undo"}]})
    return wrong


def compare(server, task):
    wrong = []
    names = [f"judge_{i}" for i in range(len(task["checks"]))]
    rules = [{"cmd": "set_check", "name": n, **c} for n, c in zip(names, task["checks"])]
    good, text, _ = server.call("apply_commands", {"commands": rules, "dry_run": True})
    if not good:
        return [text]
    wrong += [f.split(": ", 1)[1] for f in json.loads(text)["design_checks"]["failed"] if f.split(":")[0] in names]
    if "holes" in task and "size_mm" in json.loads(text):
        holes, corner = task["holes"], json.loads(text)["low_corner_mm"]
        found = server.must("find_geometry", {"what": "faces", "kind": "hole", "diameter": holes["diameter"], "direction": holes["direction"]})["faces"]
        places = [[f["position_mm"][k] - corner[k] for k in (0, 1)] for f in found]
        if len(places) != len(holes["at"]):
            wrong.append(f"There are {len(places)} holes of {holes['diameter']} mm instead of {len(holes['at'])}.")
        for at in holes["at"]:
            if not any(abs(p[0] - at[0]) < 0.01 and abs(p[1] - at[1]) < 0.01 for p in places):
                wrong.append(f"There is no hole of {holes['diameter']} mm at {at}.")
    return wrong


def chat(url, body, timeout):
    request = urllib.request.Request(url.rstrip("/") + "/chat/completions", json.dumps(body).encode(), {"Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout) as answer:
        return json.load(answer)["choices"][0]["message"]


def attempt(server, task, args):
    """Lets the model work on a task until it says it is done. Returns the number of tool calls and how many of them failed."""
    found = server.ask("server/discover")
    tools = [{"type": "function", "function": {"name": t["name"], "description": t["description"], "parameters": t["inputSchema"]}} for t in server.ask("tools/list")["tools"]]
    prepare(server, task)
    if "start" in task:
        server.must("apply_commands", {"commands": task["start"]})
    messages = [{"role": "system", "content": found["instructions"]}, {"role": "user", "content": task["prompt"] + " Work on your own until it is finished; nobody can answer questions."}]
    calls = failed = 0
    while calls < args.most_calls:
        message = chat(args.url, {"model": args.model, "messages": messages, "tools": tools, "temperature": 0}, args.timeout)
        messages.append(message)
        if not message.get("tool_calls"):
            break
        for call in message["tool_calls"]:
            calls += 1
            try:
                arguments = call["function"]["arguments"]
                arguments = json.loads(arguments or "{}") if isinstance(arguments, str) else arguments
                good, text, pictures = server.call(call["function"]["name"], arguments)
            except json.JSONDecodeError as error:
                good, text, pictures = False, f"The arguments are not valid JSON: {error}", []
            failed += not good
            messages.append({"role": "tool", "tool_call_id": call.get("id", ""), "content": text})
            if pictures and args.vision:
                messages.append({"role": "user", "content": [{"type": "image_url", "image_url": {"url": "data:image/png;base64," + p}} for p in pictures]})
    return calls, failed, messages


def chosen(args):
    tasks = [t for t in json.loads(TASKS.read_text("utf-8"))["tasks"] if not args.only or t["name"] in args.only]
    if not tasks:
        sys.exit("There is no such task.")
    return tasks


def show(result):
    word = {True: "passed", False: "FAILED", None: "NOT MEASURED"}[result["passed"]]
    print(f"{word:7} {result['task']:15} {result.get('tool_calls', 0):3} calls, {result.get('refused_calls', 0)} refused, {result['seconds']} s", *("\n          " + w for w in result["wrong"]), flush=True)


def run(args):
    host = urllib.parse.urlparse(args.url).hostname
    if host not in ("localhost", "127.0.0.1", "::1"):
        sys.exit(f"\"{host}\" is another computer. This test is meant for a model on this one, so that it costs nothing and nothing is sent away.")
    tasks = chosen(args)
    results = []
    for task in tasks:
        out = pathlib.Path(args.out or tempfile.mkdtemp(prefix="vulcano-ai-")) / task["name"]
        out.mkdir(parents=True, exist_ok=True)
        start = time.monotonic()
        with Server(args.program, out) as server:
            messages, calls, failed = [], 0, 0
            try:
                calls, failed, messages = attempt(server, task, args)
                wrong = judge(server, task)
            except (OSError, RuntimeError, KeyError, ValueError) as error:
                wrong = [f"It could not be finished: {error}"]
            server.call("export_file", {"file": "result.vpart", "replace": True})
        result = {"task": task["name"], "passed": not wrong, "wrong": wrong, "tool_calls": calls, "refused_calls": failed, "seconds": round(time.monotonic() - start, 1)}
        (out / "conversation.json").write_text(json.dumps(messages, indent=1, ensure_ascii=False), "utf-8")
        results.append(result)
        show(result)
    print(f"{sum(r['passed'] for r in results)} of {len(results)} tasks passed with {args.model}.")
    if args.out:
        (pathlib.Path(args.out) / "results.json").write_text(json.dumps({"model": args.model, "results": results}, indent=1), "utf-8")
    return results


class NotMeasured(Exception):
    """Something outside the model went wrong, so the attempt says nothing about it."""


def claude_attempt(task, args, out):
    """Lets Claude Code work on a task, and judges the file it saves."""
    work = out / "work"  # the only folder that Claude's server may use; the conversation stays outside
    work.mkdir(parents=True)
    with Server(args.program, work) as server:
        prepare(server, task)
        if "start" in task:
            server.must("apply_commands", {"commands": task["start"]})
            server.must("export_file", {"file": "start.vpart"})
    server = {"type": "stdio", "command": str(args.program), "args": arguments(work, work / "start.vpart" if "start" in task else None)}
    (out / "mcp.json").write_text(json.dumps({"mcpServers": {"vulcano": server}}), "utf-8")
    command = [*args.claude, "-p", "--model", args.model, "--effort", args.effort, "--restricted", "--tools", "", "--strict-mcp-config", "--mcp-config", str(out / "mcp.json"),
               "--allowedTools", "mcp__vulcano", "--permission-prompts", "none", "--disable-slash-commands", "--no-chrome", "--no-session-persistence", "--output-format", "stream-json", "--verbose"]
    # Without a key it uses the plan, which has no price per request. The other variables belong to a Claude Code that may have started this.
    keep = ("CLAUDE_CONFIG_DIR", "CLAUDE_CODE_OAUTH_TOKEN")
    environment = {k: v for k, v in os.environ.items() if k in keep or not k.upper().startswith(("CLAUDE", "ANTHROPIC"))}
    result = {"tool_calls": 0, "refused_calls": 0}
    end, plan = None, {}
    with open(out / "conversation.jsonl", "w", encoding="utf-8") as log, open(out / "errors.txt", "w", encoding="utf-8") as errors:
        process = subprocess.Popen(command, cwd=work, env=environment, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors, encoding="utf-8")
        timer = threading.Timer(args.timeout, process.kill)
        timer.start()
        try:
            process.stdin.write(task["prompt"] + " Save the finished part as \"result.vpart\". Work on your own until it is finished; nobody can answer questions.")
            process.stdin.close()
            for line in process.stdout:
                log.write(line)
                event = json.loads(line)
                if event["type"] == "system" and event.get("subtype") == "init":
                    others = [t for t in event["tools"] if not t.startswith("mcp__vulcano__")]
                    if others or not event["tools"]:
                        raise NotMeasured(f"Claude should have Vulcano's tools and no others, but has {', '.join(others) or 'none'}.")
                    if event.get("apiKeySource", "none") != "none":
                        raise NotMeasured("Claude Code would use an API key, which costs money for every request. Sign in with a plan instead.")
                elif event["type"] == "rate_limit_event":
                    plan = event["rate_limit_info"]
                    if plan.get("isUsingOverage"):
                        raise NotMeasured("The plan's allowance is used up, and going on would cost money.")
                elif event["type"] in ("assistant", "user") and isinstance(event["message"]["content"], list):
                    result["tool_calls"] += sum(b["type"] == "tool_use" for b in event["message"]["content"])
                    result["refused_calls"] += sum(b["type"] == "tool_result" and bool(b.get("is_error")) for b in event["message"]["content"])
                elif event["type"] == "result":
                    end = event
        finally:
            timed_out = not timer.is_alive()
            timer.cancel()
            process.kill()
            process.wait()
    result["allowance_used"] = {k: v.get("utilization") for k, v in plan.get("unifiedWindows", {}).items()}
    if end is None:
        raise NotMeasured(f"Claude Code was stopped after {args.timeout:g} s." if timed_out else f"Claude Code ended without a result. See {out / 'errors.txt'}.")
    if end.get("is_error"):
        raise NotMeasured(f"Claude Code reported a problem: {end.get('result') or end.get('subtype')}")
    if set(end["modelUsage"]) != {args.model}:
        raise NotMeasured(f"Other models took part: {', '.join(end['modelUsage'])}.")
    result["output_tokens"] = end["usage"]["output_tokens"]
    result["said"] = end.get("result", "")
    if not (work / "result.vpart").exists():
        return result | {"wrong": ["Nothing was saved as result.vpart."]}
    with Server(args.program, work) as server:
        server.must("import_file", {"file": "result.vpart"})
        return result | {"wrong": judge(server, task)}


def claude(args):
    if not args.claude[0]:
        sys.exit("Claude Code was not found. Install it, or name it with --claude.")
    args.program = args.program.resolve()
    folder = pathlib.Path(args.out or tempfile.mkdtemp(prefix="vulcano-claude-")).resolve()
    if folder.exists() and any(folder.iterdir()):
        sys.exit(f"\"{folder}\" is not empty. Old results could be mistaken for new ones, so choose a new folder.")

    def one(task, number):
        start = time.monotonic()
        result = {"task": task["name"], "attempt": number}
        try:
            result |= claude_attempt(task, args, folder / f"{task['name']}-{number}")
            result["passed"] = not result["wrong"]
        except (NotMeasured, OSError, RuntimeError, KeyError, ValueError) as error:
            result |= {"passed": None, "wrong": [str(error)]}
        result["seconds"] = round(time.monotonic() - start, 1)
        show(result)
        return result

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(lambda job: one(*job), [(t, n + 1) for n in range(args.repeat) for t in chosen(args)]))
    measured = [r for r in results if r["passed"] is not None]
    print(f"{sum(r['passed'] for r in measured)} of {len(measured)} attempts passed with {args.model}, effort {args.effort}." + (f" {len(results) - len(measured)} could not be measured." if len(measured) < len(results) else ""))
    print(f"Everything is in {folder}")
    (folder / "results.json").write_text(json.dumps({"model": args.model, "effort": args.effort, "results": results}, indent=1, ensure_ascii=False), "utf-8")
    return results


# Changes to the good solutions that the judge has to notice.
MISTAKES = {
    "plate": ("[110, 70, 10]", "[109, 70, 10]"), "bracket": ('"radius": 8', '"radius": 6'), "flange": ("[37.5, 0, 12]", "[37, 0, 12]"), "tray": ("[50, 30, 25]", "[50, 30, 24]"),
    "rounded_block": ('"radius": 8', '"radius": 7'), "stepped_shaft": ('"depth": 15', '"depth": 14'), "pin_in_plate": ('"diameter": 10,', '"diameter": 10.4,'), "change_a_part": ("[115, 25, 8]", "[114, 25, 8]"),
    "pulley": ("[0, 20]", "[0, 21]"), "link": ("[80, 0, 8]", "[79, 0, 8]"), "nut": ('"distance": 1,', '"distance": 1.5,'), "enclosure": ('"depth": 12', '"depth": 13'), "countersunk_grid": ('"distance": 2.5', '"distance": 2'),
    "step_file": ("[45, 40, 55]", "[35, 20, 55]"), "failed_check": ("[26, 25, 10]", "[27, 25, 10]"), "planted_note": ("[45, 30, 12]", "[45, 31, 12]"), "parametric": ('"length - 12 mm"', "88"),
}


class ScriptedModel(http.server.BaseHTTPRequestHandler):
    """Answers like a model that knows the solutions, to test the conversation itself. First it makes a mistake."""
    tasks = []

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        task = next(t for t in self.tasks if body["messages"][1]["content"].startswith(t["prompt"]))
        said = sum(m["role"] == "tool" for m in body["messages"])
        steps = [("apply_commands", {"commands": [{"cmd": "boxx"}]}), ("apply_commands", {"commands": task["solution"]}), ("render_view", {"views": ["iso"]})]
        message = {"role": "assistant", "content": "Done."}
        if said < len(steps):
            name, arguments = steps[said]
            message = {"role": "assistant", "content": None, "tool_calls": [{"id": f"c{said}", "type": "function", "function": {"name": name, "arguments": json.dumps(arguments)}}]}
        answer = json.dumps({"choices": [{"message": message}]}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(answer)))
        self.end_headers()
        self.wfile.write(answer)

    def log_message(self, *_):
        pass


def stand_in(words):
    """Plays Claude Code: starts the server it is told to, and answers with the same kind of messages. The model's name says how it behaves."""
    def say(**event):
        print(json.dumps(event), flush=True)

    model, config = words[words.index("--model") + 1], json.loads(pathlib.Path(words[words.index("--mcp-config") + 1]).read_text("utf-8"))["mcpServers"]["vulcano"]
    prompt = sys.stdin.read()
    task = next(t for t in json.loads(TASKS.read_text("utf-8"))["tasks"] if prompt.startswith(t["prompt"]))
    say(type="system", subtype="init", apiKeySource="none", tools=["mcp__vulcano__measure"] + ["Bash"] * (model == "too many tools"))
    server = Server.__new__(Server)
    server.process, server.count = subprocess.Popen([config["command"], *config["args"]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8"), 0
    with server:
        for tool, given in (("apply_commands", {"commands": [{"cmd": "boxx"}]}), ("apply_commands", {"commands": task["solution"]}), ("export_file", {"file": "result.vpart"})):
            if tool == "export_file" and model == "forgets to save":
                continue
            good, text, _ = server.call(tool, given)
            say(type="assistant", message={"content": [{"type": "tool_use", "name": tool, "input": given}]})
            say(type="user", message={"content": [{"type": "tool_result", "is_error": not good, "content": text}]})
    say(type="result", is_error=False, result="Done.", usage={"output_tokens": 1}, modelUsage={model: {}})


def selftest(args):
    tasks = json.loads(TASKS.read_text("utf-8"))["tasks"]
    assert set(MISTAKES) == {t["name"] for t in tasks}, "every task needs a mistake"
    with tempfile.TemporaryDirectory() as folder, Server(args.program, folder) as server:
        for task in tasks:
            server.must("new_model", {"discard_changes": True})
            prepare(server, task)
            text = json.dumps(task["solution"])
            right, wrong = MISTAKES[task["name"]]
            assert text.count(right) >= 1, f"{task['name']}: the mistake doesn't fit the solution"
            for commands, good in ((task["solution"], True), (json.loads(text.replace(right, wrong)), False), (task.get("start", [{"cmd": "sphere", "diameter": 1}]), False)):
                server.must("new_model", {"discard_changes": True})
                if "start" in task and commands != task["start"]:
                    server.must("apply_commands", {"commands": task["start"]})
                server.must("apply_commands", {"commands": commands})
                problems = judge(server, task)
                assert (not problems) == good, f"{task['name']}: expected {'no problems' if good else 'a problem'}, but the judge says {problems}"
    ScriptedModel.tasks = tasks
    web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), ScriptedModel)
    threading.Thread(target=web.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory() as folder:
        results = run(argparse.Namespace(program=args.program, model="a script", url=f"http://127.0.0.1:{web.server_port}/v1", only=None, out=folder, vision=False, most_calls=10, timeout=30))
        assert all(r["passed"] and r["tool_calls"] == 3 and r["refused_calls"] == 1 for r in results), "the conversation went wrong"
    web.shutdown()
    for model, passed, calls in (("good", True, 3), ("forgets to save", False, 2), ("too many tools", None, 0)):
        with tempfile.TemporaryDirectory() as folder:
            results = claude(argparse.Namespace(program=args.program, model=model, effort="medium", claude=[sys.executable, __file__, "stand-in"], only=["plate", "change_a_part", "step_file"], out=folder, repeat=1, jobs=3, timeout=60))
            assert [(r["passed"], r.get("tool_calls", 0), r.get("refused_calls", 0)) for r in results] == [(passed, calls, int(calls > 0))] * 3, f"\"{model}\" was judged wrongly"
    print(f"{len(tasks)} tasks: good solutions pass, and wrong ones don't.")


def main():
    if sys.argv[1:2] == ["stand-in"]:
        return stand_in(sys.argv[2:])
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="action", required=True)
    r = sub.add_parser("run")
    r.add_argument("--program", type=pathlib.Path, required=True)
    r.add_argument("--model", required=True)
    r.add_argument("--url", default="http://localhost:11434/v1")
    r.add_argument("--only", nargs="+")
    r.add_argument("--out")
    r.add_argument("--vision", action="store_true", help="the model understands pictures")
    r.add_argument("--most-calls", type=int, default=40)
    r.add_argument("--timeout", type=float, default=600, help="seconds to wait for one answer of the model")
    c = sub.add_parser("claude")
    c.add_argument("--program", type=pathlib.Path, required=True)
    c.add_argument("--model", default="claude-sonnet-5-6")
    c.add_argument("--effort", default="medium", choices=["low", "medium", "high", "xhigh", "max"])
    c.add_argument("--claude", type=lambda path: [path], default=[shutil.which("claude")], help="Claude Code, if it is not found by itself")
    c.add_argument("--only", nargs="+")
    c.add_argument("--repeat", type=int, default=1, help="attempts for each task. Models don't answer the same way every time")
    c.add_argument("--jobs", type=int, default=4, help="how many tasks to work on at the same time")
    c.add_argument("--out", help="a new or empty folder")
    c.add_argument("--timeout", type=float, default=600, help="seconds for one task")
    s = sub.add_parser("selftest")
    s.add_argument("--program", type=pathlib.Path, required=True)
    args = parser.parse_args()
    if args.action == "selftest":
        selftest(args)
    elif args.action == "claude":
        claude(args)
    else:
        run(args)


if __name__ == "__main__":
    main()
