#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""SHARE SETTINGS on the host: the QR encoder (native/hw_qr.h) read back by an independent reader, the snippet and
form URL (native/hw_share.h) checked by tools/compat_report.py and the issue form's field ids, and the real overlay's
flow (native/hw_overlay.c): the registry request, its answer or timeout, the text file and the screen.
Never a console acceptance claim. --preview-dir writes the screen as PPM images."""
import argparse
import re
import subprocess
import sys
import tempfile
import urllib.parse
from pathlib import Path

r = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(r / 'tools'))
sys.path.insert(0, str(r / 'tests'))
import compat_report as cr  # noqa: E402
import qr_reader  # noqa: E402

parser = argparse.ArgumentParser()
parser.add_argument('--preview-dir', type=Path)
args = parser.parse_args()
CC = ['cc', '-std=gnu11', '-O1', '-g', '-Wall', '-Werror', '-Wno-format-truncation', '-fsanitize=address,undefined',
      '-no-pie']


def build(d, name, code, extra=()):
    (d / (name + '.c')).write_text(code)
    subprocess.run(CC + ['-I' + str(r / 'native'), '-I' + str(r / 'platform/ps4'), *extra, str(d / (name + '.c')),
                         '-lpthread', '-o', str(d / name)], check=True)
    return d / name


def matrix(text):
    lines = text.strip().split('\n')
    return [[int(c) for c in row] for row in lines]


QR_DRIVER = r'''
#include <stdio.h>
#include "hw_qr.h"
static struct hw_qr qr;
int main(int argc,char **argv){
  static char buf[4096];size_t n=fread(buf,1,sizeof(buf),stdin);int max=argc>1?atoi(argv[1]):0;
  if(!hw_qr_encode((const unsigned char*)buf,n,max,&qr)){puts("NONE");return 0;}
  printf("%d %d %d\n",qr.version,qr.ecc,qr.mask);
  for(int y=0;y<qr.size;y++){for(int x=0;x<qr.size;x++)putchar('0'+qr.dark[y*qr.size+x]);putchar('\n');}
}
'''


def test_qr(d):
    exe = build(d, 'qr', QR_DRIVER)
    capacity = {lvl: {v: cr_capacity(v, lvl) for v in range(1, 21)} for lvl in 'LM'}
    lengths = [0, 1, 2, 7, 13, 14, 26, 42, 62, 84, 106, 122, 152, 180, 213, 251, 287, 331, 362, 412, 450, 504, 560,
               624, 666, 700, 790, 858]
    for n in lengths:
        payload = bytes((i * 37 + n) % 256 for i in range(n))
        out = subprocess.run([exe], input=payload, capture_output=True, check=True).stdout.decode()
        head, _, body = out.partition('\n')
        version, ecc, mask = map(int, head.split())
        got, rv, level, rmask = qr_reader.read(matrix(body))
        assert got == payload and rv == version and rmask == mask and level == 'LM'[ecc], (n, version, level)
        # the smallest version at M, or at L only when no version up to 20 holds it at M
        fits_m = [v for v in range(1, 21) if capacity['M'][v] >= n]
        expected = (fits_m[0], 'M') if fits_m else (min(v for v in range(1, 21) if capacity['L'][v] >= n), 'L')
        assert (version, level) == expected, (n, version, level, expected)
    out = subprocess.run([exe], input=b'x' * 859, capture_output=True, check=True).stdout.decode()
    assert out.strip() == 'NONE'
    out = subprocess.run([exe, '5'], input=b'x' * 200, capture_output=True, check=True).stdout.decode()
    assert out.strip() == 'NONE'


def cr_capacity(version, level):
    """Byte-mode capacity from the reader's own tables (independent of the encoder's arithmetic)."""
    raw = {1: 26, 2: 44, 3: 70, 4: 100, 5: 134, 6: 172, 7: 196, 8: 242, 9: 292, 10: 346, 11: 404, 12: 466, 13: 532,
           14: 581, 15: 655, 16: 733, 17: 815, 18: 901, 19: 991, 20: 1085}[version]  # ISO/IEC 18004 table 1
    data = raw - qr_reader.ECC_PER_BLOCK[level][version] * qr_reader.BLOCKS[level][version]
    return (data * 8 - 4 - (8 if version < 10 else 16)) // 8


SHARE_DRIVER = r'''
#include <stdio.h>
#include <stdlib.h>
#include "hw_share.h"
int main(int argc,char **argv){
  struct pw_share s={0};char snippet[400],url[800],text[2048];
  snprintf(s.exe,sizeof(s.exe),"%s",argv[1]);s.bits=atoi(argv[2]);snprintf(s.mode,sizeof(s.mode),"%s",argv[3]);
  s.dlls_read=argv[4][0]!='?';if(s.dlls_read) pw_share_dlls(argv[4],s.dlls,sizeof(s.dlls));
  s.render=argv[5][0]=='?'?NULL:argv[5];s.fps=argv[6];s.fg=atoi(argv[7]);s.stretch=atoi(argv[8]);s.pad=argv[9];
  s.cursor=argv[10];s.swapsticks=atoi(argv[11]);s.swapbuttons=atoi(argv[12]);s.rsmouse=atoi(argv[13]);s.keys=argv[14];
  snprintf(s.version,sizeof(s.version),"%s",argv[15]);snprintf(s.release,sizeof(s.release),"%s",argv[16]);
  if(argc>18){s.steam_app=strtoul(argv[17],NULL,10);snprintf(s.steam_mode,sizeof(s.steam_mode),"%s",argv[18]);}
  if(!pw_share_snippet(&s,snippet,sizeof(snippet))) return 2;
  size_t u=pw_share_url(&s,snippet,url,sizeof(url));
  if(!pw_share_text(&s,snippet,u?url:"",text,sizeof(text))) return 3;
  printf("%s\n%s\n%s",snippet,url,text);
}
'''


def issue_body(snippet, **over):
    fields = {'Game': 'Some game', 'Executable': 'game.exe', 'Where the game comes from': 'Other', 'Status': 'Works',
              'OrbisDesk version': '05.73', 'Console model': 'PS4 Pro', 'Console firmware': '12.50',
              'Architecture': '32-bit', 'Execution mode': 'auto (Automatic, recommended)',
              'Steam launch mode': 'Not a Steam game', 'OrbisDesk settings snippet': '```text\n%s\n```' % snippet,
              'Privacy': '- [X] none'}
    fields.update(over)
    return '\n\n'.join('### %s\n\n%s' % item for item in fields.items())


def test_share(d):
    exe = build(d, 'share', SHARE_DRIVER)
    template = (r / '.github/ISSUE_TEMPLATE/compat-report.yml').read_text()
    ids = set(re.findall(r'^\s+id: (\w+)$', template, re.MULTILINE))
    dll_raw = 'DXGI.dll:Native, Builtin|d3d9:builtin|bad name:native|xinput1_3:|foo:sometimes|D3D11:builtin,native'
    run = lambda *a: subprocess.run([exe, *a], capture_output=True, check=True).stdout.decode()
    out = run('MDK.exe', '32', 'translator', dll_raw, 'default', '30', '1', '0', 'x360', 'always', '0', '1', '1',
              'custom', '05.73', 'ALPHA-2')
    snippet, url, text = out.split('\n', 2)
    assert snippet == ('odc1;exe=mdk.exe;bits=32;mode=translator;dll=dxgi:native,builtin|xinput1_3:disabled|'
                       'd3d11:builtin,native;render=default;fps=30;fg=1;stretch=0;pad=x360;cursor=always;swapsticks=0;'
                       'swapbuttons=1;rsmouse=1;keys=custom;ver=05.73;rel=ALPHA-2'), snippet
    report = cr.build_report(cr.parse_issue_body(issue_body(snippet)), 9, '2026-12-05T00:00:00Z')
    assert report['exe'] == 'mdk.exe' and report['execution_mode'] == 'translator' and report['exported']
    assert report['dll_overrides'] == {'dxgi': 'native,builtin', 'xinput1_3': 'disabled', 'd3d11': 'builtin,native'}
    assert report['overlay'] == {'fps_limit': '30', 'renderer': 'default', 'controller': 'x360', 'cursor': 'always',
                                 'key_mapping': 'custom', 'frame_gen': True, 'stretch': False, 'swap_sticks': False,
                                 'swap_buttons': True, 'right_stick_mouse': True}
    assert report['orbisdesk'] == {'version': '05.73', 'release': 'ALPHA-2'} and report['bits'] == '32'
    parts = urllib.parse.urlsplit(url)
    assert (parts.scheme, parts.netloc, parts.path) == ('https', 'github.com', '/jl-casella/OrbisDesk/issues/new')
    query = urllib.parse.parse_qs(parts.query, strict_parsing=True)
    assert query.pop('template') == ['compat-report.yml'] and set(query) <= ids, set(query) - ids
    assert query['snippet'] == [snippet] and query['exe'] == ['MDK.exe'] and query['orbisdesk_version'] == ['05.73']
    assert 'Execution mode: translator\r\n' in text and 'DLL overrides: dxgi=native,builtin xinput1_3=disabled' in text
    assert snippet + '\r\n' in text and url + '\r\n' in text and 'Renderer: default\r\n' in text
    assert len(url) < 700, len(url)
    # a 64-bit program without a registry answer: no renderer, no mode, no DLLs; an exe the form refuses is left out
    out = run('Game;64.exe', '64', '', '?', '?', 'auto', '0', '1', 'generic', 'game', '1', '0', '0', 'none', '', '')
    snippet, url, text = out.split('\n', 2)
    assert snippet == ('odc1;bits=64;fps=auto;fg=0;stretch=1;pad=generic;cursor=game;swapsticks=1;swapbuttons=0;'
                       'rsmouse=0;keys=none'), snippet
    assert 'exe=' not in url and 'Execution mode: not read' in text and 'DLL overrides: not read' in text
    assert 'Renderer: not applicable (64-bit)' in text and 'OrbisDesk version: unknown' in text
    report = cr.build_report(cr.parse_issue_body(issue_body(snippet, Executable='game64.exe')), 10, '2026-12-05')
    assert report['bits'] == '64' and report['overlay']['fps_limit'] == 'auto' and 'dll_overrides' not in report
    for private in ('\\Users\\', '/home/', '@', 'steamid'):
        assert private not in text.replace('https://github.com/', '')
    # a Steam game Big Picture started: its app id and launch mode stand in for the form's empty Steam fields (#173)
    out = run('AssassinsCreedIIGame.exe', '32', 'auto', '', 'default', '30', '1', '0', 'generic', 'game', '0', '0', '0',
              'none', '04.51', 'BETA-1', '33230', 'compat')
    steam_snippet = out.split('\n', 1)[0]
    assert ';mode=auto;app=33230;steam=compat;' in steam_snippet, steam_snippet
    report = cr.build_report(cr.parse_issue_body(issue_body(
        steam_snippet, Executable='AssassinsCreedIIGame.exe', **{'Where the game comes from': 'Steam',
                                                                 'Steam launch mode': '_No response_'})), 11, '2026-12-06')
    assert report['steam_app_id'] == 33230 and report['steam'] == {'launch_mode': 'compat'}, report
    # app 0 (a non-Steam game, or none running) adds neither
    out = run('MDK.exe', '32', 'auto', '', 'default', '30', '1', '0', 'generic', 'game', '0', '0', '0', 'none', '', '',
              '0', 'online')
    assert 'app=' not in out.split('\n', 1)[0] and 'steam=' not in out.split('\n', 1)[0]
    return url


OVERLAY_DRIVER = r'''
#include <assert.h>
#define CONFIG_FILE "overlay.ini"
#define TYPE_FILE "padtype.txt"
#define PADMAP_DIR "padmaps"
#define PADMAP_DEFAULT_DIR "padmaps-default"
#define COMPAT_DIR "compat"
#include <stdio.h>
#include "OVERLAY_SOURCE"
int pw_trace_level=0;
static uint64_t now_us=1000000;
uint64_t sceKernelGetProcessTime(void){return now_us;}
void pw_hw_pad_key(uint32_t vk,int down){}
void pw_hw_pad_set_mouse(int on){}
void pw_hw_cursor_moved(void){}
int pw_hw_overlay_exit_title(int ask){return 0;}
unsigned int pw_wine_vk_presents(void){return 0;}
void pw_hw_pad_profile_reload(const char *exe){}
const char *pw_hw_app_version(void){return "05.73";}
const char *pw_hw_app_release(void){return "ALPHA-2";}
static void reply_get(void){char b[128],c[128];pw_hw_overlay_render_poll(b,sizeof(b));assert(!strncmp(b,"get ",4));snprintf(c,sizeof(c),"get 0 0 %s",b+4);pw_hw_overlay_render_result(c);}
static char *slurp(const char *name){static char b[8192];FILE *f=fopen(name,"r");if(!f)return NULL;size_t n=fread(b,1,sizeof(b)-1,f);fclose(f);b[n]=0;return b;}
static void dump_qr(const char *name){FILE *f=fopen(name,"w");assert(f);for(int y=0;y<share_qr.size;y++){for(int x=0;x<share_qr.size;x++)fputc('0'+share_qr.dark[y*share_qr.size+x],f);fputc('\n',f);}fclose(f);
 f=fopen("url.txt","w");fputs(share_url,f);fclose(f);}
static void ppm(const char *path,const struct surface *s){FILE *f=fopen(path,"wb");assert(f);fprintf(f,"P6\n%d %d\n255\n",s->width,s->height);for(int y=0;y<s->height;y++)for(int x=0;x<s->width;x++){uint32_t c=s->pixels[y*s->pitch+x];unsigned char rgb[]={c>>16,c>>8,c};fwrite(rgb,1,3,f);}fclose(f);}
int main(int argc,char **argv){
 char req[260];
 unlink(CONFIG_FILE);unlink(TYPE_FILE);
 init();view=VIEW_PANEL;profile_default_pad=TYPE_GENERIC;
 pw_profiles_note(&profile_history,"MDK.exe",32,0);
 assert(profile_select("MDK.exe"));reply_get();
 fps_choice=2;fps_choose();framegen_toggle();type_choice=TYPE_X360;pad_choose();profile_store(IT_SWAPBUTTONS,1);
 mkdir(PADMAP_DIR,0777);FILE *keys=fopen(PADMAP_DIR "/MDK.exe.ini","w");fputs("cross = space\n",keys);fclose(keys);
 /* SYSTEM's third item opens the screen and asks the registry worker once */
 enum {W=1280,H=720};uint32_t *pixels=calloc(W*H,sizeof(*pixels));struct surface s={pixels,W,W,H};
 focus=FOCUS_ITEMS;section=SEC_SYSTEM;item=2;assert(section_items[SEC_SYSTEM][2]==IT_SHARE);
 if(argc>1)for(int l=0;l<LANGS;l++){lang=l;for(int i=0;i<W*H;i++)pixels[i]=0xff303640;draw_panel(&s,0,0);ppm(l==LANG_EN?"panel-system-en.ppm":"panel-system-es.ppm",&s);}
 lang=LANG_EN;
 panel_input(ORBIS_PAD_BUTTON_CROSS,0);assert(view==VIEW_SHARE && share_state==SHARE_WAITING);
 pw_hw_overlay_share_poll(req,sizeof(req));assert(!strcmp(req,"get MDK.exe"));
 pw_hw_overlay_share_poll(req,sizeof(req));assert(!strcmp(req,"-"));
 pw_hw_overlay_share_result("0 translator 0 other.exe\tdxgi:native");assert(share_state==SHARE_WAITING);
 pw_hw_overlay_share_result("0 translator 0 MDK.exe\tdxgi:native, builtin|d3d9:builtin");
 assert(share_state==SHARE_READY && share_answered && share_saved && share_qr_ok && share_qr_of_url);
 char *text=slurp(COMPAT_DIR "/MDK.exe.txt");assert(text);
 assert(strstr(text,"Execution mode: translator\r\n") && strstr(text,"DLL overrides: dxgi=native,builtin\r\n"));
 assert(strstr(text,"FPS limit: 60\r\n") && strstr(text,"Frame generation: on\r\n") && strstr(text,"Controller: x360\r\n"));
 assert(strstr(text,"Swap A/B and X/Y: on\r\n") && strstr(text,"Key mapping: custom\r\n") && strstr(text,"Renderer: default\r\n"));
 assert(strstr(text,"OrbisDesk version: 05.73 ALPHA-2\r\n") && strstr(text,share_snippet) && strstr(text,share_url));
 dump_qr("qr-answered.txt");
 if(argc>1){lang=LANG_EN;draw_share(&s);ppm("share-en.ppm",&s);lang=LANG_ES;draw_share(&s);ppm("share-es.ppm",&s);lang=LANG_EN;}
 /* X reads again; without an answer the screen still shows the overlay's own settings */
 share_input(ORBIS_PAD_BUTTON_CROSS);assert(share_state==SHARE_WAITING);
 now_us+=RENDER_ANSWER_US-1;assert(!share_expire(now_us));now_us+=1;assert(share_expire(now_us));
 assert(share_state==SHARE_READY && !share_answered && share_saved);
 text=slurp(COMPAT_DIR "/MDK.exe.txt");assert(strstr(text,"Execution mode: not read") && strstr(text,"DLL overrides: not read"));
 assert(!strstr(share_snippet,"mode=") && strstr(share_snippet,"fps=60"));
 if(argc>1){draw_share(&s);ppm("share-timeout.ppm",&s);}
 pw_hw_overlay_share_result("0 auto 0 MDK.exe\t");assert(!share_answered);  /* late: ignored */
 share_input(ORBIS_PAD_BUTTON_CIRCLE);assert(view==VIEW_PANEL);
 /* a 64-bit profile, and no profile at all */
 pw_profiles_note(&profile_history,"Unity64.exe",64,0);assert(profile_select("Unity64.exe"));reply_get();
 share_open();pw_hw_overlay_share_poll(req,sizeof(req));pw_hw_overlay_share_result("0 exclusive 2 Unity64.exe\t");
 assert(share.bits==64 && !share.render && !strcmp(share.mode,"exclusive") && strstr(share_snippet,"bits=64;mode=exclusive;fps="));
 view=VIEW_PANEL;edit_program[0]=0;share_open();assert(view==VIEW_PANEL && toast_until_us);
 for(int l=0;l<LANGS;l++)for(int i=0;i<STRINGS;i++)assert(strings[l][i]);
 free(pixels);
 puts("PASS: SHARE SETTINGS item, one registry request, answer, wrong-exe and late answers ignored, timeout, text file, QR of the form URL, 64-bit and empty profiles");
 return 0;
}
'''


def test_overlay(d):
    source = r / 'native/hw_overlay.c'
    text = source.read_text()
    inc = d / 'include/orbis'
    inc.mkdir(parents=True, exist_ok=True)
    (inc / 'libkernel.h').write_text('#include <stdint.h>\n#include <sys/types.h>\nuint64_t sceKernelGetProcessTime(void);'
                                     'size_t sceKernelGetDirectMemorySize(void);int sceKernelAvailableDirectMemorySize(void);\n')
    buttons = sorted(set(re.findall(r'ORBIS_PAD_BUTTON_\w+', text)))
    (inc / 'Pad.h').write_text('typedef struct {unsigned buttons;int connected;struct {unsigned char x,y;} leftStick,'
                               'rightStick;struct {unsigned char l2,r2;} analogButtons;unsigned char unrelated[32];} '
                               'OrbisPadData;\n' + ''.join('#define %s (1u<<%d)\n' % (n, i) for i, n in enumerate(buttons)))
    code = OVERLAY_DRIVER.replace('OVERLAY_SOURCE', str(source))
    (d / 'overlay.c').write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-O1', '-g', '-ffunction-sections', '-fdata-sections',
                    '-fsanitize=address,undefined', '-no-pie', '-Wl,--gc-sections', '-I' + str(d / 'include'),
                    '-I' + str(r / 'native'), '-I' + str(r / 'platform/ps4'), str(d / 'overlay.c'), '-lpthread',
                    '-o', str(d / 'overlay')], check=True)
    work = d / 'run'
    work.mkdir()
    out = subprocess.run([str(d / 'overlay')] + (['preview'] if args.preview_dir else []), cwd=work, check=True,
                         timeout=60, capture_output=True, text=True)
    print(out.stdout.strip().split('\n')[-1])
    url = (work / 'url.txt').read_text()
    got, version, level, _ = qr_reader.read(matrix((work / 'qr-answered.txt').read_text()))
    assert got.decode() == url and level in 'LM', (version, level)
    query = urllib.parse.parse_qs(urllib.parse.urlsplit(url).query)
    report = cr.build_report(cr.parse_issue_body(issue_body(query['snippet'][0])), 11, '2026-12-05')
    assert report['execution_mode'] == 'translator' and report['dll_overrides'] == {'dxgi': 'native,builtin'}
    assert report['overlay']['fps_limit'] == '60' and report['overlay']['controller'] == 'x360'
    if args.preview_dir:
        args.preview_dir.mkdir(parents=True, exist_ok=True)
        for image in work.glob('*.ppm'):
            (args.preview_dir / image.name).write_bytes(image.read_bytes())
    return version


with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    test_qr(d)
    print('ok qr: versions 1-20, levels M and L, read back with the independent reader and its RS syndromes')
    url = test_share(d)
    print('ok share: snippet accepted by compat_report.py, form field ids, text file, %d-character URL' % len(url))
    version = test_overlay(d)
    print('ok overlay: the form URL in a version %d QR, read back' % version)
