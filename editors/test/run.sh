#!/bin/sh
# sh editors/test/run.sh <output directory> <istle executable> <file.ist> ...: what make editors-test
# runs.
#
# Compares the colors that each grammar gives to sample.ist with sample.expected, the indentation of
# Vim and Emacs with the layout of the files, reads the files with the Tree-sitter grammar, and debugs
# a program in VS Code, which the first run downloads to <output directory>-vscode. Needs tree-sitter, vim, nvim, emacs, node and npm, as docs/tech-stack.md says.

set -u

output=$1
istle=$2
shift 2
sample=editors/test/sample.ist
expected=editors/test/sample.expected

for tool in tree-sitter vim nvim emacs node npm; do
    command -v "$tool" >/dev/null || {
        echo "$tool not found: see Editors in docs/tech-stack.md" >&2
        exit 1
    }
done
rm -rf "$output" && mkdir -p "$output" || exit 1
if [ ! -d editors/vscode/node_modules/@vscode/test-electron ]; then
    (cd editors/vscode && npm ci --ignore-scripts --no-audit --no-fund) || exit 1
fi

failures=0
check() { # <what> <expected file> <file>
    if diff "$2" "$3"; then
        echo "$1: ok"
    else
        echo "$1: failed"
        failures=$((failures + 1))
    fi
}

# Vim and Neovim, without the settings of the user.
in_vim() { # <script> <file> ...
    script=$1
    shift
    set -- -N -u NONE -i NONE --cmd 'set encoding=utf-8 runtimepath^=editors/vim' \
        --cmd 'filetype plugin indent on | syntax on' -S "editors/test/$script" "$@"
    case $editor in
    vim) vim -es "$@" </dev/null ;;
    nvim) nvim --headless "$@" </dev/null ;;
    esac
}

in_emacs() { # <function> <file> ...
    function=$1
    shift
    emacs -Q --batch -L editors/emacs -l editors/test/emacs-test.el -f "$function" "$@"
}

grep -c '[^[:space:]]' /dev/null "$@" | awk -F: '{ sum += $NF } END { print sum " lines" }' \
    >"$output/lines"

# The slowest parts run at once: each writes to files of its own.
for editor in vim nvim; do
    INDENTATION_OUTPUT="$output/$editor.indentation" in_vim vim-indentation.vim "$@" &
done
in_emacs emacs-test-indentation "$@" >"$output/emacs.indentation" &
wait

node editors/test/textmate-colors.js "$sample" >"$output/vscode.colors"
check "vscode, colors" "$expected" "$output/vscode.colors"

for editor in vim nvim; do
    COLORS_OUTPUT="$output/$editor.colors" in_vim vim-colors.vim "$sample"
    check "$editor, colors" "$expected" "$output/$editor.colors"
    check "$editor, indentation" "$output/lines" "$output/$editor.indentation"
done

in_emacs emacs-test-colors "$sample" >"$output/emacs.colors"
check "emacs, colors" "$expected" "$output/emacs.colors"
check "emacs, indentation" "$output/lines" "$output/emacs.indentation"

tree-sitter query -p editors/tree-sitter editors/tree-sitter/queries/highlights.scm "$sample" \
    2>"$output/tree-sitter.log" >"$output/tree-sitter.captures"
node editors/test/tree-sitter-colors.js "$sample" <"$output/tree-sitter.captures" \
    >"$output/tree-sitter.colors"
check "tree-sitter, colors" "$expected" "$output/tree-sitter.colors"

if tree-sitter parse -q -p editors/tree-sitter "$@" 2>>"$output/tree-sitter.log"; then
    echo "tree-sitter, $# files read: ok"
else
    echo "tree-sitter, $# files read: failed"
    failures=$((failures + 1))
fi

# VS Code writes much that is of no use unless the test fails.
if node editors/test/vscode-debugger.js "$istle" "$output-vscode" >"$output/vscode-debugger.log" 2>&1; then
    echo "vscode, debugger: ok"
else
    grep -v '^\[' "$output/vscode-debugger.log" | tail -n 40
    echo "vscode, debugger: failed, see $output/vscode-debugger.log"
    failures=$((failures + 1))
fi

# The parser in the repository is the one that the grammar gives.
cp -R editors/tree-sitter "$output/generated"
if (cd "$output/generated" && tree-sitter generate) &&
    diff -r editors/tree-sitter/src "$output/generated/src"; then
    echo "tree-sitter, parser: ok"
else
    echo "tree-sitter, parser: failed, run tree-sitter generate in editors/tree-sitter"
    failures=$((failures + 1))
fi

[ "$failures" -eq 0 ]
