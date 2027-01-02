#!/usr/bin/env python3
"""demo.py <out.html> [title]: the phone page in one file, with the pretend PC inside, to try on a phone and for the checks beside it."""
import base64, pathlib, re, sys
HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
WEB = ROOT / 'src/orbislink/http/web'
read = lambda path: path.read_text(encoding='utf-8')
SCENES = [('busy', 'A enviar um jogo'), ('convert', 'A converter um disco'), ('several', 'Várias consolas'), ('other', 'Outro aparelho a instalar'), ('cap', 'Capturas de uma PS4'), ('cap-ps5', 'Capturas de uma PS5'), ('tv', 'Servida pela TV'), ('offline', 'Consola desligada'), ('empty', 'Sem pastas escolhidas'), ('login', 'Emparelhar (código 123456)')]
icon = (WEB / re.search(r'alias="icon.svg">([^<]+)<', read(WEB / 'web.qrc')).group(1)).resolve() if 'alias="icon.svg"' in read(WEB / 'web.qrc') else WEB / 'icon.svg'
body = re.search(r'<body>(.*)</body>', read(WEB / 'index.html'), re.S).group(1).replace('src="/icon.svg"', 'src="data:image/svg+xml;base64,' + base64.b64encode(icon.read_bytes()).decode() + '"')
js, n = re.subn(r"const portuguese = [^;]+;", 'const portuguese = true;', read(WEB / 'app.js'), count=1)
assert n == 1
css = read(WEB / 'app.css') + '''
html{padding:0!important;color-scheme:dark!important}
html body{background:var(--room);color:var(--text);font:inherit}
#demo form{max-height:calc(100dvh - 24px);overflow:auto}
#demo .consoles{gap:6px}
#demo .choice{display:block;width:100%;min-height:46px;padding:10px 16px;border:0;border-radius:18px;color:var(--text);font:500 16px/1.3 var(--type);text-align:left}
#demo .choice:active{background:var(--press)}
'''
bar = '<dialog id="demo" class="ask" aria-labelledby="demo-title"><form method="dialog"><h2 id="demo-title">O que queres ver?</h2><p class="soft">Jogos inventados. Para voltares aqui, toca em Sair.</p><div class="consoles">' + ''.join(f'<button type="button" class="choice" value="{v}">{t}</button>' for v, t in SCENES) + '</div></form></dialog>'
tab = "if(/^cap/.test(demoSim.scene()))setTimeout(()=>document.getElementById('tab-3').click(),500);"
scripts = [read(HERE / 'set2/sim.js'), read(HERE / 'set2/covers.js'), read(HERE / 'set2/scenes.js'), read(HERE / 'demo.js'), js, tab]
out = f'''<title>{sys.argv[2] if len(sys.argv) > 2 else 'Página do telemóvel'}</title>
<meta name="theme-color" content="#06050D">
<meta name="claude:viewport-fit-sides" content="cover">
<meta name="claude:search" content="Working example of the OrbisLink phone page, with made-up games and captures. The viewer browses the library, picks games to install, watches the queue, opens captures and switches between example situations. Dark violet mobile interface, a companion app prototype for a game console.">
<style>{css}</style>
{bar}{body}''' + ''.join('<script>' + one.replace('</script', '<\\/script') + '</script>\n' for one in scripts)
pathlib.Path(sys.argv[1]).write_text(out, encoding='utf-8')
print(len(out))
