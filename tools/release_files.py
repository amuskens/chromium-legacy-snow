#!/usr/bin/env python3
"""The files shipped next to Chromium.app, in the .tar.gz and on the disk image: "Read Me.txt"
and "Credits and Licences.txt" (the repository's CREDITS.txt, also in the app's Resources).
make_app.py writes them into the output folder. usage: release_files.py <out dir> <build>"""
import os, sys, shutil
import builds

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = 'https://github.com/amuskens/chromium-legacy-snow'

README = '''Chromium Snow {release}
{rule}

Chromium {chromium} for Mac OS X 10.6.8 Snow Leopard (64-bit Intel Macs): Chromium
Legacy's build of Chromium (made for Mac OS X 10.7 and later), patched to run on 10.6.{experimental}

INSTALL
Drag Chromium.app to the Applications folder (or anywhere else) and open it. The first start
takes a while. It keeps its settings in ~/Library/Application Support/Chromium, like any
Chromium, and logs to ~/Library/Logs/ChromiumSnow.log. To remove it, drag it to the Trash.

READ THIS FIRST: SECURITY
This is Chromium from May 2024 on an operating system Apple stopped patching in 2013. Neither
gets security fixes any more, and every Chromium bug fixed since then, some of them used in
real attacks, is still in it. Use it to keep an old Mac useful, not for banking, work accounts
or anything you couldn't stand to lose, and keep away from sites you don't trust. Turn on
Settings > Privacy and security > Security > "Always use secure connections". What the project
changes and what is weaker than on a supported Mac: docs/SECURITY.md on the project page.

SETTINGS
Pages are drawn on the graphics card. If pages or video look wrong, use software rendering:
open Terminal and type
    defaults write org.chromium.Chromium SnowGPU -bool NO
(and "defaults delete org.chromium.Chromium SnowGPU" to go back). Other settings and the known
issues are in the README on the project page. If 10.6 asks whether Chromium may use
"Chromium Safe Storage" in your keychain, choose Always Allow: that is where it keeps the key
to your saved passwords.

PROJECT
{project}
Version {release}: the Chromium Legacy release {build}, Chromium Snow release {snow}.
Credits and licences: "Credits and Licences.txt", and chrome://credits in the browser.
Chromium Snow is a hobby project, not made or endorsed by Google, Apple or the Chromium Legacy
project. It comes with no warranty (see the licences).
'''

def write(outdir, build):
    build, b = builds.get(build)
    release = builds.release(build)
    title = 'Chromium Snow ' + release
    experimental = ''
    if build != builds.DEFAULT:
        experimental = ('\n\nThis build is EXPERIMENTAL: Chromium Legacy build %s is a development snapshot of\n'
                        'Chromium, not a stable release. Chromium Snow %s is the recommended one.'
                        % (build, builds.get(builds.DEFAULT)[1]['chromium'].split('.')[0]))
    text = README.format(release=release, rule='=' * len(title), chromium=b['chromium'], build=build,
                         snow=builds.snow_release(), project=PROJECT, experimental=experimental)
    with open(os.path.join(outdir, 'Read Me.txt'), 'w') as fh: fh.write(text)
    shutil.copyfile(os.path.join(HERE, '..', 'CREDITS.txt'), os.path.join(outdir, 'Credits and Licences.txt'))
    for f in ('Read Me.txt', 'Credits and Licences.txt'): os.chmod(os.path.join(outdir, f), 0o644)

if __name__ == '__main__':
    write(sys.argv[1], sys.argv[2])
