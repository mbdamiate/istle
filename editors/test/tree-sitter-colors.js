// tree-sitter query <queries> <file> | node tree-sitter-colors.js <file>: the colors that the
// Tree-sitter grammar gives with its highlight queries.
const fs = require("fs");
const { show } = require("./colors.js");

const kinds = {
  comment: "comment",
  string: "string",
  "constant.character.escape": "escape",
  "constant.numeric": "number",
  "string.special.symbol": "keyword",
  "constant.builtin": "constant",
  keyword: "special",
  function: "definition",
};

const lines = fs.readFileSync(process.argv[2], "utf8").split("\n");
// Columns of Tree-sitter count bytes.
const unit = (row, column) => Buffer.from(lines[row]).subarray(0, column).toString().length;
const kindsOfLines = lines.map(() => []);

// An escape comes over the string around it.
const captures = [];
const pattern =
  /capture: (?:\d+ - )?([\w.]+), start: \((\d+), (\d+)\), end: \((\d+), (\d+)\)/;
for (const line of fs.readFileSync(0, "utf8").split("\n")) {
  const found = pattern.exec(line);
  if (found && kinds[found[1]]) {
    const [startRow, startColumn, endRow, endColumn] = found.slice(2).map(Number);
    captures.push({ kind: kinds[found[1]], startRow, startColumn, endRow, endColumn });
  }
}
const isEscape = (capture) => (capture.kind === "escape" ? 1 : 0);
captures.sort((a, b) => isEscape(a) - isEscape(b));
for (const { kind, startRow, startColumn, endRow, endColumn } of captures) {
  for (let row = startRow; row <= endRow; row++) {
    const end = row === endRow ? unit(row, endColumn) : lines[row].length;
    for (let i = row === startRow ? unit(row, startColumn) : 0; i < end; i++) {
      kindsOfLines[row][i] = kind;
    }
  }
}
show(lines, kindsOfLines);
