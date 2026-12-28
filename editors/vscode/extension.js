// Starts the language server of Istle and its debug adapter, when the settings say where they are.
const vscode = require("vscode");
const { LanguageClient } = require("vscode-languageclient/node");

let client;

async function start() {
  const settings = vscode.workspace.getConfiguration("istle");
  const server = settings.get("languageServer");
  if (!server) {
    return;
  }
  client = new LanguageClient(
    "istle",
    "Istle",
    { command: settings.get("command"), args: [server] },
    { documentSelector: [{ scheme: "file", language: "istle" }] },
  );
  try {
    await client.start();
  } catch (error) {
    client = undefined;
    vscode.window.showErrorMessage(`The language server of Istle did not start: ${error.message}`);
  }
}

async function stop() {
  const running = client;
  client = undefined;
  if (running) {
    await running.stop();
  }
}

// Says how to start the debug adapter, which starts the program.
const adapters = {
  createDebugAdapterDescriptor() {
    const settings = vscode.workspace.getConfiguration("istle");
    return new vscode.DebugAdapterExecutable(settings.get("command"), [settings.get("debugAdapter")]);
  },
};

// Completes what launch.json says, or what F5 gives without one.
const configurations = {
  resolveDebugConfiguration(folder, configuration) {
    const settings = vscode.workspace.getConfiguration("istle");
    if (!settings.get("debugAdapter")) {
      vscode.window.showErrorMessage(
        "To debug, istle.debugAdapter has to be the path of tools/debug-adapter/main.ist.",
      );
      return undefined;
    }
    const document = vscode.window.activeTextEditor?.document;
    if (!configuration.type && !configuration.request && document?.languageId === "istle") {
      Object.assign(configuration, {
        type: "istle",
        request: "launch",
        name: "Istle",
        program: document.uri.fsPath,
      });
    }
    configuration.istle ??= settings.get("command");
    configuration.cwd ??= folder?.uri.fsPath;
    return configuration;
  },
};

exports.activate = async (context) => {
  context.subscriptions.push(
    vscode.debug.registerDebugAdapterDescriptorFactory("istle", adapters),
    vscode.debug.registerDebugConfigurationProvider("istle", configurations),
  );
  // One change of the settings at a time, so that no server is left behind.
  let last = start();
  context.subscriptions.push(
    vscode.workspace.onDidChangeConfiguration((event) => {
      if (event.affectsConfiguration("istle")) {
        last = last.then(stop).then(start);
      }
    }),
  );
  await last;
};

exports.deactivate = stop;
