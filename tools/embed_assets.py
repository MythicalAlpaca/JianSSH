#!/usr/bin/env python3
"""Generate embedded assets; never reads fonts at application runtime."""
import pathlib
root = pathlib.Path(__file__).resolve().parents[1]
out = root / 'build/generated'
out.mkdir(parents=True, exist_ok=True)
assets = [('ui_font', root/'assets/fonts/DroidSansFallbackFull.ttf'), ('mono_font', root/'assets/fonts/DejaVuSansMono.ttf'), ('ui_sans', root/'assets/fonts/DejaVuSans.ttf')]
for name, path in assets:
    data = path.read_bytes()
    text = '#pragma once\ninline const unsigned char '+name+'[] = {\n'
    text += '\n'.join(','.join(str(b) for b in data[i:i+24])+',' for i in range(0,len(data),24))
    text += '\n};\n'
    target = out / (name+'.hpp')
    if not target.exists() or target.read_text() != text:
        target.write_text(text)
icon = (root/'assets/icon.rgba').read_bytes()
icon_text = ('#pragma once\ninline constexpr int app_icon_width = 256;\n'
             'inline constexpr int app_icon_height = 256;\n'
             'inline const unsigned char app_icon_rgba[] = {\n')
icon_text += '\n'.join(','.join(str(b) for b in icon[i:i+24])+',' for i in range(0,len(icon),24))
icon_text += '\n};\n'
target = out/'app_icon.hpp'
if not target.exists() or target.read_text() != icon_text: target.write_text(icon_text)
print('Embedded fonts and application icon generated')
