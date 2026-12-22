" vim -S vim-colors.vim <file>, with $COLORS_OUTPUT: writes the colors that the syntax of Vim gives.
let s:kinds = {'istleComment': 'comment', 'istleString': 'string', 'istleEscape': 'escape',
      \ 'istleNumber': 'number', 'istleKeyword': 'keyword', 'istleConstant': 'constant',
      \ 'istleSpecial': 'special', 'istleDefinition': 'definition'}
let s:shown = []
if &filetype !=# 'istle'
  call add(s:shown, 'the type of the file is ' . &filetype)
endif
for s:row in range(1, line('$'))
  let s:run = ['', '']
  let s:column = 1
  for s:character in split(getline(s:row), '\zs')
    let s:kind = get(s:kinds, synIDattr(synID(s:row, s:column, 1), 'name'), '')
    if s:kind !=# s:run[0]
      if s:run[0] !=# ''
        call add(s:shown, s:row . ' ' . join(s:run, ' '))
      endif
      let s:run = [s:kind, '']
    endif
    let s:run[1] .= s:character
    let s:column += strlen(s:character)
  endfor
  if s:run[0] !=# ''
    call add(s:shown, s:row . ' ' . join(s:run, ' '))
  endif
endfor
call writefile(s:shown, $COLORS_OUTPUT)
qall!
