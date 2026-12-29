#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""How well does an AI model use Vulcano? (feature AI-08). Uses only Python's standard library.

ai_eval.py run --program PATH/vulcano --model NAME [--url http://localhost:11434/v1] [--only TASK ...] [--out FOLDER] [--vision]
    Gives every task in tests/ai/tasks.json to a model on this computer, and judges the parts it makes. Works with every program that
    offers the usual chat interface, such as Ollama or the server of llama.cpp. Both are free. Nothing leaves this computer.
ai_eval.py selftest --program PATH/vulcano
    Checks the tasks and the judge without a model: good solutions must pass and wrong ones must not.
"""
import argparse
import http.server
import json
import pathlib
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


class Server:
    """`vulcano mcp`, as an AI client uses it."""

    def __init__(self, program, folder):
        self.process = subprocess.Popen([str(program), "mcp", "--allow", str(folder)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, encoding="utf-8")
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


def judge(server, task):
    """Everything that is wrong with the open model, as a list of texts."""
    wrong = []
    report = server.must("run_checks", {})
    wrong += report["problems"]
    names = [f"judge_{i}" for i in range(len(task["checks"]))]
    rules = [{"cmd": "set_check", "name": n, **c} for n, c in zip(names, task["checks"])]
    good, text, _ = server.call("apply_commands", {"commands": rules, "dry_run": True})
    if not good:
        return wrong + [text]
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


def run(args):
    host = urllib.parse.urlparse(args.url).hostname
    if host not in ("localhost", "127.0.0.1", "::1"):
        sys.exit(f"\"{host}\" is another computer. This test is meant for a model on this one, so that it costs nothing and nothing is sent away.")
    tasks = [t for t in json.loads(TASKS.read_text("utf-8"))["tasks"] if not args.only or t["name"] in args.only]
    if not tasks:
        sys.exit("There is no such task.")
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
        print(f"{'passed' if not wrong else 'FAILED':7} {task['name']:15} {calls:3} calls, {failed} refused, {result['seconds']} s", *("\n          " + w for w in wrong), flush=True)
    passed = sum(r["passed"] for r in results)
    print(f"{passed} of {len(results)} tasks passed with {args.model}.")
    if args.out:
        (pathlib.Path(args.out) / "results.json").write_text(json.dumps({"model": args.model, "results": results}, indent=1), "utf-8")
    return results


# Changes to the good solutions that the judge has to notice.
MISTAKES = {
    "plate": ("[110, 70, 10]", "[109, 70, 10]"), "bracket": ('"radius": 8', '"radius": 6'), "flange": ("[37.5, 0, 12]", "[37, 0, 12]"), "tray": ("[50, 30, 25]", "[50, 30, 24]"),
    "rounded_block": ('"radius": 8', '"radius": 7'), "stepped_shaft": ('"depth": 15', '"depth": 14'), "pin_in_plate": ('"diameter": 10,', '"diameter": 10.4,'), "change_a_part": ("[115, 25, 8]", "[114, 25, 8]"),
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


def selftest(args):
    tasks = json.loads(TASKS.read_text("utf-8"))["tasks"]
    assert set(MISTAKES) == {t["name"] for t in tasks}, "every task needs a mistake"
    with tempfile.TemporaryDirectory() as folder, Server(args.program, folder) as server:
        for task in tasks:
            text = json.dumps(task["solution"])
            right, wrong = MISTAKES[task["name"]]
            assert text.count(right) >= 1, f"{task['name']}: the mistake doesn't fit the solution"
            for commands, good in ((task["solution"], True), (json.loads(text.replace(right, wrong, 1)), False), (task.get("start", [{"cmd": "sphere", "diameter": 1}]), False)):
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
    print(f"{len(tasks)} tasks: good solutions pass, and wrong ones don't.")


def main():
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
    s = sub.add_parser("selftest")
    s.add_argument("--program", type=pathlib.Path, required=True)
    args = parser.parse_args()
    if args.action == "selftest":
        selftest(args)
    else:
        run(args)


if __name__ == "__main__":
    main()
