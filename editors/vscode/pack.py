"""Packs the extension into build/bombus-VERSION.vsix (the repository's), without
vsce: a .vsix is a zip with a manifest, a content-types file and the
extension's files under extension/. The bombus binaries in build/dist/PLATFORM/
(built for each platform with a C compiler) go in as extension/bin/PLATFORM/, so the extension needs
nothing else installed."""
import json, os, sys, zipfile
from xml.sax.saxutils import escape

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.normpath(os.path.join(here, '..', '..'))
pkg = json.load(open(os.path.join(here, 'package.json'), encoding='utf-8'))
files = ['package.json', 'extension.js', 'README.md']
page = os.path.join(root, 'build', 'playground.html')   # built by build.sh (editors/web/playground.mjs)
if not os.path.isfile(page):
    sys.exit('pack.py: no build/playground.html: run build.sh with zig and node there')
dist = os.path.join(root, 'build', 'dist')
binaries = []
no_binaries = '--no-binaries' in sys.argv   # a package without them runs bombus from PATH or bombus.path
if os.path.isdir(dist):
    for platform in sorted(os.listdir(dist)):
        for name in ('bombus', 'bombus.exe'):
            if os.path.isfile(os.path.join(dist, platform, name)):
                binaries.append((os.path.join(dist, platform, name), f'extension/bin/{platform}/{name}'))
def q(v):
    return escape(v, {'"': '&quot;'})


if not binaries and not no_binaries:
    sys.exit('pack.py: no bombus binaries in build/dist/PLATFORM/: build them first, or pass --no-binaries')
manifest = f'''<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="{q(pkg['name'])}" Version="{q(pkg['version'])}" Publisher="{q(pkg['publisher'])}" />
    <DisplayName>{escape(pkg['displayName'])}</DisplayName>
    <Description xml:space="preserve">{escape(pkg['description'])}</Description>
    <Categories>{escape(','.join(pkg['categories']))}</Categories>
    <Properties>
      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="{q(pkg['engines']['vscode'])}" />
      <Property Id="Microsoft.VisualStudio.Code.ExtensionKind" Value="workspace" />
    </Properties>
  </Metadata>
  <Installation><InstallationTarget Id="Microsoft.VisualStudio.Code" /></Installation>
  <Dependencies />
  <Assets><Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true" /></Assets>
</PackageManifest>
'''
# the Unix binaries have no extension: an Override each
overrides = ''.join(f'<Override PartName="/{inside}" ContentType="application/octet-stream" />'
                    for _, inside in binaries if not inside.endswith('.exe'))
types = f'''<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension=".json" ContentType="application/json" /><Default Extension=".js" ContentType="application/javascript" /><Default Extension=".md" ContentType="text/markdown" /><Default Extension=".html" ContentType="text/html" /><Default Extension=".vsixmanifest" ContentType="text/xml" /><Default Extension=".exe" ContentType="application/octet-stream" />{overrides}</Types>
'''
os.makedirs(os.path.join(root, 'build'), exist_ok=True)
out = os.path.join(root, 'build', f"{pkg['name']}-{pkg['version']}.vsix")
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    z.writestr('extension.vsixmanifest', manifest)
    z.writestr('[Content_Types].xml', types)
    for f in files:
        z.write(os.path.join(here, f), 'extension/' + f)
    z.write(page, 'extension/playground.html')
    for f, inside in binaries:
        info = zipfile.ZipInfo(inside, date_time=(2026, 1, 1, 0, 0, 0))
        info.external_attr = 0o100755 << 16   # a regular file, executable on Unix
        info.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(info, open(f, 'rb').read())
print(f'{out} ({len(binaries)} binaries: {", ".join(i.split("/")[2] for _, i in binaries) or "none"})')
