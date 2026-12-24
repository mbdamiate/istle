" Indentation of Istle as istle format does it, in Vim and Neovim.
if exists("b:did_indent")
  finish
endif
let b:did_indent = 1

setlocal nolisp autoindent
setlocal indentexpr=IstleIndent(v:lnum)
setlocal indentkeys=!^F,o,O

let b:undo_indent = "setlocal lisp< autoindent< indentexpr< indentkeys<"

if exists("*IstleIndent")
  finish
endif

let s:cpo_save = &cpo
set cpo&vim

" The names after which istle format indents a body, as cli/layout.c lists them.
let s:body = '^\%(define\|function\|macro\|let\|loop\|if\|match\|when\|unless\|use\|export\|test'
      \ . '\|test-fault\|property\|with-.*\)$'

" A property up to its names, which come after its text.
let s:property = '(property\s\+"\%(\\.\|[^"\\]\)*"\s*$'

" The last row before this one that starts with a parenthesis outside a string, or 1. A string may
" hold code of Istle, whose rows look like any other, so only reading from the first row tells them
" apart. The rows found stay until the text changes.
function! s:Start(row) abort
  if get(b:, 'istle_starts_tick', -1) != b:changedtick
    let b:istle_starts = []
    let l:string = 0
    let l:current = 0
    for l:text in getline(1, '$')
      let l:current += 1
      if !l:string && l:text[0] ==# '('
        call add(b:istle_starts, l:current)
      endif
      if stridx(l:text, '"') < 0
        continue
      endif
      let l:at = 0
      while 1
        let [l:token, l:start, l:at] = matchstrpos(l:text, l:string ? '\\.\|"' : '[";]', l:at)
        if l:start < 0 || l:token ==# ';'
          break
        elseif l:token ==# '"'
          let l:string = !l:string
        endif
      endwhile
    endfor
    let b:istle_starts_tick = b:changedtick
  endif
  let l:low = 0
  let l:high = len(b:istle_starts)
  while l:low < l:high
    let l:middle = (l:low + l:high) / 2
    if b:istle_starts[l:middle] < a:row
      let l:low = l:middle + 1
    else
      let l:high = l:middle
    endif
  endwhile
  return l:low > 0 ? b:istle_starts[l:low - 1] : 1
endfunction

" The lists and vectors still open where the row starts, from the outermost to the innermost, or a
" single -1 when it starts inside a string. Each one has the row and the column where it opens, both
" from 1, and where the list that is its first element, if it is one, closes. It reads the text and
" not its colors, which Vim is slow to give backwards, from the row that s:Start
" gives: the code above the row is taken to have its layout already.
function! s:Open(row) abort
  let l:open = []
  let l:string = 0
  let l:current = s:Start(a:row)
  while l:current < a:row
    let l:text = getline(l:current)
    let l:at = 0
    while 1
      let [l:token, l:start, l:at] = matchstrpos(l:text, l:string ? '\\.\|"' : '[][()";]', l:at)
      if l:start < 0 || l:token ==# ';'
        break
      elseif l:token ==# '"'
        let l:string = !l:string
      elseif l:token ==# '(' || l:token ==# '['
        call add(l:open, {'row': l:current, 'column': l:start + 1, 'first': [0, 0]})
      elseif !l:string && !empty(l:open)
        let l:closed = remove(l:open, -1)
        if !empty(l:open) && l:open[-1].row == l:closed.row
              \ && l:open[-1].column + 1 == l:closed.column
          let l:open[-1].first = [l:current, l:start + 1]
        endif
      endif
    endwhile
    let l:current += 1
  endwhile
  return l:string ? [-1] : l:open
endfunction

function! IstleIndent(row) abort
  let l:open = s:Open(a:row)
  if empty(l:open)
    return 0
  elseif l:open[-1] is -1
    return -1
  endif
  let l:around = l:open[-1]
  let l:text = getline(l:around.row)
  let l:inside = virtcol([l:around.row, l:around.column])
  let l:rest = l:text[l:around.column :]
  let l:before = strpart(l:text, 0, l:around.column - 1)
  if l:before =~# '^\s*$' && l:around.row > 1
    let l:before = getline(l:around.row - 1)
  endif
  " A vector, the parameters of a function, the names of a let or a loop, or a list of fixed values.
  if l:text[l:around.column - 1] ==# '[' || l:rest =~# '^\s*\%($\|[]:";)[]\|-\=\d\)'
        \ || strpart(l:text, 0, l:around.column - 1) =~# '(\%(function\|macro\|let\|loop\)\s\+$'
        \ || l:before =~# s:property
    return l:inside
  endif
  if l:rest[0] ==# '('
    if l:around.first[0] != l:around.row
      return l:inside + 1
    endif
    let l:name = ''
    let l:end = l:around.first[1]
  else
    let l:name = matchstr(l:rest, '^[^[:blank:]()\[\]";]*')
    let l:end = l:around.column + strlen(l:name)
  endif
  let l:argument = matchend(l:text, '^\s*', l:end)
  if l:name =~# s:body || l:argument >= strlen(l:text) || l:text[l:argument] ==# ';'
    return l:inside + 1
  endif
  return virtcol([l:around.row, l:argument + 1]) - 1
endfunction

let &cpo = s:cpo_save
unlet s:cpo_save
