// node vscode-debugger.js <istle executable> <directory for VS Code>: debugs a program in VS Code.
//
// The first use downloads VS Code to the directory. The rest of this file runs inside it, in run().
const fs = require("fs");
const os = require("os");
const path = require("path");

const version = "1.151.1"; // as docs/tech-stack.md says
const root = path.join(__dirname, "..", "..");
const extension = path.join(root, "editors", "vscode");

const source = `(use standard-streams print)
(define add
  (function (point more)
    (let (sum (+ (get point :x) more))
      (print sum)
      sum)))
(define total (add (table :x 1) 2))
`;

async function start(istle, cachePath) {
  const { runTests } = require(path.join(extension, "node_modules", "@vscode/test-electron"));
  // A short path: the socket of VS Code goes there too.
  const directory = fs.mkdtempSync(path.join(fs.realpathSync("/tmp"), "istle-vscode-"));
  const workspace = path.join(directory, "workspace");
  const settings = path.join(directory, "data", "User");
  fs.mkdirSync(workspace);
  fs.mkdirSync(settings, { recursive: true });
  fs.writeFileSync(path.join(workspace, "sum.ist"), source);
  fs.writeFileSync(
    path.join(settings, "settings.json"),
    JSON.stringify({
      "istle.command": path.resolve(istle),
      "istle.debugAdapter": path.join(root, "tools", "debug-adapter", "main.ist"),
      "telemetry.telemetryLevel": "off",
      "update.mode": "none",
    }),
  );
  try {
    await runTests({
      version,
      cachePath: path.resolve(cachePath),
      extensionDevelopmentPath: extension,
      extensionTestsPath: __filename,
      launchArgs: [
        workspace,
        `--user-data-dir=${path.join(directory, "data")}`,
        `--extensions-dir=${path.join(directory, "extensions")}`,
        "--disable-workspace-trust",
        "--skip-welcome",
        "--skip-release-notes",
      ],
    });
  } finally {
    fs.rmSync(directory, { recursive: true, force: true });
  }
}

// --- Inside VS Code ---

const assert = require("assert");

function within(promise, what) {
  const late = new Promise((_, reject) => {
    setTimeout(() => reject(new Error(`${what} took too long`)), 30000);
  });
  return Promise.race([promise, late]);
}

async function debug(vscode, terminal) {
  // What waits for each event of the adapter, and the events that nothing waited for yet.
  const waiting = new Map();
  const received = new Map();
  let output = "";
  const next = (name) =>
    within(
      new Promise((resolve) => {
        const events = received.get(name) ?? [];
        events.length > 0 ? resolve(events.shift()) : waiting.set(name, resolve);
      }),
      name,
    );
  const tracker = vscode.debug.registerDebugAdapterTrackerFactory("istle", {
    createDebugAdapterTracker: () => ({
      onDidSendMessage(message) {
        if (message.type !== "event") {
          return;
        }
        if (message.event === "output" && message.body.category === "stdout") {
          output += message.body.output;
        }
        const resolve = waiting.get(message.event);
        waiting.delete(message.event);
        if (resolve) {
          resolve(message.body);
        } else {
          received.set(message.event, [...(received.get(message.event) ?? []), message.body]);
        }
      },
    }),
  });
  try {
    const folder = vscode.workspace.workspaceFolders[0];
    const file = vscode.Uri.joinPath(folder.uri, "sum.ist");
    await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(file));
    const line = new vscode.SourceBreakpoint(new vscode.Location(file, new vscode.Position(4, 0)));
    vscode.debug.addBreakpoints([line]);
    // Without a name, as F5 does without a launch.json, or as one of its configurations.
    const configuration = terminal
      ? {}
      : { type: "istle", request: "launch", name: "sum", program: file.fsPath, console: "internalConsole" };
    assert(await within(vscode.debug.startDebugging(folder, configuration), "the start"));

    const stop = await next("stopped");
    assert.strictEqual(stop.reason, "breakpoint");
    const session = vscode.debug.activeDebugSession;
    const { stackFrames } = await session.customRequest("stackTrace", { threadId: stop.threadId });
    assert.deepStrictEqual([stackFrames[0].name, stackFrames[0].line], ["add", 5]);
    const { scopes } = await session.customRequest("scopes", { frameId: stackFrames[0].id });
    const { variables } = await session.customRequest("variables", scopes[0]);
    const sum = variables.find((variable) => variable.name === "sum");
    assert.strictEqual(sum.value, "3");

    await vscode.commands.executeCommand("workbench.action.debug.continue");
    await next("terminated");
    if (!terminal) {
      assert.strictEqual(output, "3\n");
    }
    vscode.debug.removeBreakpoints([line]);
  } finally {
    tracker.dispose();
  }
}

exports.run = async () => {
  const vscode = require("vscode");
  await debug(vscode, false);
  await debug(vscode, true);
};

if (require.main === module) {
  start(process.argv[2], process.argv[3]).catch((error) => {
    console.error(error);
    process.exit(1);
  });
}
