// What the tests of the colors share. Each program shows the colors of a file in one form, so that
// one list of expected colors fits every editor: a line of the file, a kind, and the text.
// Shows runs of the same kind, given the lines of the file and the kind of each UTF-16 unit.
exports.show = (lines, kindsOfLines) => {
  lines.forEach((line, row) => {
    let start = 0;
    for (let column = 1; column <= line.length; column++) {
      if (column === line.length || kindsOfLines[row][column] !== kindsOfLines[row][start]) {
        const kind = kindsOfLines[row][start];
        if (kind !== undefined) {
          console.log(`${row + 1} ${kind} ${line.slice(start, column)}`);
        }
        start = column;
      }
    }
  });
};
