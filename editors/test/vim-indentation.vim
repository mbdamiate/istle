" vim -S vim-indentation.vim <file> ..., with $INDENTATION_OUTPUT: writes each line that the mode of
" Vim indents in another way than the files, and at last how many lines it looked at.
let s:shown = []
let s:count = 0
for s:file in argv()
  execute 'edit ' . fnameescape(s:file)
  for s:row in range(1, line('$'))
    if getline(s:row) =~# '^\s*$'
      continue
    endif
    let s:count += 1
    let s:column = IstleIndent(s:row)
    if s:column != -1 && s:column != indent(s:row)
      call add(s:shown, s:file . ':' . s:row . ': ' . s:column . ' columns, not ' . indent(s:row))
    endif
  endfor
endfor
call add(s:shown, s:count . ' lines')
call writefile(s:shown, $INDENTATION_OUTPUT)
qall!
