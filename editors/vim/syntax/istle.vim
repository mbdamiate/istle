" Colors for Istle, in Vim and Neovim.
if exists("b:current_syntax")
  finish
endif

let s:cpo_save = &cpo
set cpo&vim

" Every character but blanks, control characters and the ASCII punctuation that no name may have.
let s:name = '[^\x01-\x20"#$''(),.:;@[\\\]^`{|}~\x7f]'

" Where two of these start at the same place, the last one wins. A whole name matches first, so that
" nothing inside it does.
execute 'syntax match istleName "' . escape(s:name, '"') . '\+"'
execute 'syntax match istleNumber "-\=\d\+\%(\.\d\+\)\=\%(e-\=\d\+\)\=\%(\.\|' . escape(s:name, '"') . '\)\@!"'
execute 'syntax match istleConstant "\%(nil\|true\|false\)' . escape(s:name, '"') . '\@!"'
execute 'syntax match istleKeyword ":' . escape(s:name, '"') . '\+"'

" The special forms, then the macros of the prelude. tests/editors_test.c checks these names.
let s:special = 'define\|function\|let\|loop\|match\|again\|if\|do\|quote\|try\|macro\|template'
      \ . '\|unquote\|unquote-splicing\|use\|package\|export\|documentation\|source-path'
      \ . '\|and\|or\|when\|unless\|assert'
execute 'syntax match istleSpecial "\%((\s*\)\@<=\%(' . s:special . '\)' . escape(s:name, '"') . '\@!"'
execute 'syntax match istleDefinition "\%((\s*define\s\+\)\@<=' . escape(s:name, '"') . '\+"'

syntax match istleEscape contained "\\[ntr"\\]"
syntax region istleString start=+"+ skip=+\\.+ end=+"+ contains=istleEscape,@Spell
syntax match istleComment ";.*$" contains=@Spell

" A string can start many lines above.
syntax sync fromstart

highlight default link istleNumber Number
highlight default link istleConstant Constant
highlight default link istleKeyword Identifier
highlight default link istleSpecial Statement
highlight default link istleDefinition Function
highlight default link istleEscape SpecialChar
highlight default link istleString String
highlight default link istleComment Comment

let b:current_syntax = "istle"

let &cpo = s:cpo_save
unlet s:cpo_save s:name s:special
