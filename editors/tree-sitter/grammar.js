// The syntax of Istle, as core/reader.c reads it. `tree-sitter generate` makes src/ from this file.

// Every character but blanks, control characters and the ASCII punctuation that no name may have.
const nameCharacter = "[^\\x00-\\x20\"#$'(),.:;@\\[\\\\\\]^`{|}~\\x7f]";
const nameStart = "[^\\x00-\\x20\"#$'(),.:;@\\[\\\\\\]^`{|}~\\x7f0-9+-]";
const afterSign = "[^\\x00-\\x20\"#$'(),.:;@\\[\\\\\\]^`{|}~\\x7f0-9]";

module.exports = grammar({
  name: "istle",

  extras: ($) => [/[ \t\r\n]/, $.comment],

  rules: {
    source: ($) => repeat($._form),

    _form: ($) =>
      choice($.list, $.vector, $.string, $.number, $.keyword, $.nil, $.boolean, $.symbol),

    list: ($) => seq("(", repeat($._form), ")"),
    vector: ($) => seq("[", repeat($._form), "]"),

    string: ($) => seq('"', repeat(choice($._text, $.escape)), '"'),
    // Above a comment, so that a semicolon inside a string starts none.
    _text: () => token.immediate(prec(1, /[^"\\]+/)),
    escape: () => token.immediate(/\\[ntr"\\]/),

    number: () => /-?[0-9]+(\.[0-9]+)?(e-?[0-9]+)?/,
    keyword: () => new RegExp(`:${nameCharacter}+`),
    nil: () => "nil",
    boolean: () => choice("true", "false"),

    // A sign followed by a digit starts a number.
    symbol: () =>
      token(
        choice(
          new RegExp(`${nameStart}${nameCharacter}*`),
          new RegExp(`[+-](${afterSign}${nameCharacter}*)?`),
        ),
      ),

    comment: () => /;[^\n]*/,
  },

  word: ($) => $.symbol,
});
