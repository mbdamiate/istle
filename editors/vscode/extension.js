// Starts the language server of Istle, when the settings say where it is.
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

exports.activate = async (context) => {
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
