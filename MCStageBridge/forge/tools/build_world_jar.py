"""Build against the original Forge 47.4.29 named classpath; produce an SRG JAR."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile

root = Path(__file__).resolve().parents[1]
a = argparse.ArgumentParser()
a.add_argument('--jdk', required=True, type=Path)
a.add_argument('--classpath-file', required=True, type=Path,
               help='A single native-separator classpath line with the original Forge and compile dependency jars')
a.add_argument('--mappings', required=True, type=Path)
a.add_argument('--renamer', required=True, type=Path)
a.add_argument('--output', required=True, type=Path)
a = a.parse_args()
jdk = a.jdk.resolve() / 'bin'
exe = '.exe' if os.name == 'nt' else ''
cp = a.classpath_file.read_text(encoding='utf-8').strip()
libs = [str(Path(p).resolve(strict=True)) for p in cp.split(os.pathsep)]
if not any(Path(p).name == 'forge-1.20.1-47.4.29.jar' for p in libs):
    raise SystemExit('Use the original named Forge 47.4.29 dependency')
out = a.output.resolve()
if out.exists():
    raise SystemExit(f'Refusing to overwrite {out}')
if not out.parent.is_dir():
    raise SystemExit(f'Create the output folder first: {out.parent}')
res = root / 'src' / 'main' / 'resources'
src = root / 'src' / 'main' / 'java'
with tempfile.TemporaryDirectory() as t:
    tmp = Path(t)
    classes = tmp / 'classes'
    classes.mkdir()
    subprocess.run([str(jdk / ('javac' + exe)), '--release', '17', '-proc:none', '-encoding', 'UTF-8',
                    '-classpath', os.pathsep.join(libs), '-d', str(classes),
                    *map(str, sorted(src.rglob('*.java')))], check=True)
    with zipfile.ZipFile(tmp / 'named.jar', 'x', zipfile.ZIP_DEFLATED) as jar:
        jar.writestr('META-INF/MANIFEST.MF', 'Manifest-Version: 1.0\r\nMixinConfigs: mcstagebridge.source.mixins.json\r\n\r\n')
        for base in (classes, res):
            for p in sorted(base.rglob('*')):
                if p.is_file():
                    jar.write(p, p.relative_to(base).as_posix())
    mapped = tmp / 'runtime.jar'
    cmd = [str(jdk / ('java' + exe)), '-jar', str(a.renamer.resolve(strict=True)), '--input', str(tmp / 'named.jar'),
           '--output', str(mapped), '--map', str(a.mappings.resolve(strict=True)), '--threads', '2']
    for lib in libs:
        cmd += ['--lib', lib]
    subprocess.run(cmd, check=True)
    with zipfile.ZipFile(mapped) as jar:
        entries = set(jar.namelist())
        required = {'mcstage/bridge/WorldSurfaceCapture.class', 'mcstage/bridge/WorldSurfaceCapture$Source.class',
                    'mcstage/bridge/mixin/GameRendererStageCamera.class', 'META-INF/mods.toml',
                    'META-INF/MANIFEST.MF', 'mcstagebridge.source.mixins.json', 'mcstage-world-surface.fsh'}
        assert required <= entries and jar.testzip() is None
        assert jar.read('mcstage-world-surface.fsh') == (res/'mcstage-world-surface.fsh').read_bytes()
        assert b'MixinConfigs: mcstagebridge.source.mixins.json' in jar.read('META-INF/MANIFEST.MF')
        assert all(jar.read(name)[6:8] == b'\x00\x3d' for name in entries if name.endswith('.class'))
    # The real client build has SRG symbols. Assert remapped call sites rather than relying on ZIP validity alone.
    actual = subprocess.check_output([str(jdk / ('javap' + exe)), '-v', '-p', '-classpath', str(mapped),
                     'mcstage.bridge.WorldSurfaceCapture', 'mcstage.bridge.WorldCameraStage',
                     'mcstage.bridge.mixin.GameRendererStageCamera'], text=True)
    expected = ['m_109599_(Lcom/mojang/blaze3d/vertex/PoseStack;FJZLnet/minecraft/client/Camera;',
                'com/mojang/blaze3d/pipeline/RenderTarget.m_',
                'net/minecraft/client/Minecraft.m_', 'net/minecraft/client/Camera.m_90583_',
                'net/minecraftforge/client/event/RenderLevelStageEvent$Stage.AFTER_SKY']
    assert all(s in actual for s in expected), [s for s in expected if s not in actual]
    with out.open('xb') as f:
        f.write(mapped.read_bytes())
print(f'SRG_OK {out.name} SHA256={hashlib.sha256(out.read_bytes()).hexdigest()}')
