// node textmate-colors.js <file>: the colors that the grammar of VS Code gives.
const fs = require("fs");
const path = require("path");
const { show } = require("./colors.js");

const extension = path.join(__dirname, "..", "vscode");
const modules = path.join(extension, "node_modules");
const textmate = require(path.join(modules, "vscode-textmate"));
const oniguruma = require(path.join(modules, "vscode-oniguruma"));

const kinds = {
  "comment.line.semicolon.istle": "comment",
  "string.quoted.double.istle": "string",
  "constant.character.escape.istle": "escape",
  "constant.numeric.istle": "number",
  "constant.other.keyword.istle": "keyword",
  "constant.language.istle": "constant",
  "keyword.control.istle": "special",
  "entity.name.function.istle": "definition",
};

async function main() {
  await oniguruma.loadWASM(
    fs.readFileSync(path.join(modules, "vscode-oniguruma/release/onig.wasm")),
  );
  const file = path.join(extension, "syntaxes/istle.tmLanguage.json");
  const registry = new textmate.Registry({
    onigLib: Promise.resolve({
      createOnigScanner: (patterns) => new oniguruma.OnigScanner(patterns),
      createOnigString: (text) => new oniguruma.OnigString(text),
    }),
    loadGrammar: async () => textmate.parseRawGrammar(fs.readFileSync(file, "utf8"), file),
  });
  const grammar = await registry.loadGrammar("source.istle");
  const lines = fs.readFileSync(process.argv[2], "utf8").split("\n");
  let state = textmate.INITIAL;
  const kindsOfLines = lines.map((line) => {
    const result = grammar.tokenizeLine(line, state);
    state = result.ruleStack;
    const row = [];
    for (const token of result.tokens) {
      for (let i = token.startIndex; i < Math.min(token.endIndex, line.length); i++) {
        row[i] = kinds[token.scopes[token.scopes.length - 1]];
      }
    }
    return row;
  });
  show(lines, kindsOfLines);
}

main().catch((error) => {
  console.error(error);
  process.exit(1);
});
