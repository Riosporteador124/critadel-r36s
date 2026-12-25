"""First-run installer for Critadel v1.1.007b PC (GameMaker 2.3.7 VM) with streaming Wave 5 delta."""
import argparse
import hashlib
import json
import mmap
import os
from pathlib import Path
import shutil
import signal
import struct
import sys
import zipfile
import zlib

ROOT = Path(__file__).resolve().parent
TOOLS = ROOT / 'tools'
sys.path.insert(0, str(ROOT))
import cleanup_sources as cleanup

EXPECTED_DATA_WIN_SHA = 'dcb859b50d8eff89ddc5001bddd2a20944d6238967b21f9d1d0dae3bd3ab06eb'
EXPECTED_DROID_SHA = 'a388509984c8e162df130a259a5d8db9433b9882a32cde445f441f85f5f7c74d'
EXPECTED_DROID_SIZE = 128926972


def digest(path, algorithm='sha256'):
    with path.open('rb') as source:
        return hashlib.file_digest(source, algorithm).hexdigest()


def write_atomic(path, content):
    pending = path.with_name(path.name + '.part')
    pending.write_text(content, encoding='utf-8')
    pending.replace(path)


def status(percent, title, detail='', code=0):
    print(f'[{percent:3d}%] {title} {detail}', flush=True)
    target = os.environ.get('DANI_PREP_STATUS')
    if target:
        write_atomic(Path(target), f'{percent}\n{title}\n{detail}\n{code}\n')


def ready(root, recipe, full=False):
    try:
        state = json.loads((root / 'game/installed.json').read_text(encoding='utf-8'))
        if state['recipe'] != recipe:
            return False
        refreshed = False
        for name, row in state['files'].items():
            p = (root / 'game' / name)
            if not p.resolve().is_relative_to((root / 'game').resolve()) or p.is_symlink():
                return False
            st = p.stat()
            if st.st_size != row['size']:
                return False
            copied = st.st_mtime_ns != row['mtime_ns']
            if (full or copied) and digest(p) != row['sha256']:
                return False
            if copied:
                row['mtime_ns'] = st.st_mtime_ns
                refreshed = True
        if refreshed:
            write_atomic(root / 'game/installed.json', json.dumps(state))
        return bool(state['files'])
    except (OSError, KeyError, TypeError, ValueError):
        return False


def locate_original(root, manifest):
    candidates = [p.parent for p in (root / 'gamedata').rglob('data.win') if p.is_file()]
    if len(candidates) != 1:
        raise ValueError('Pon en gamedata los archivos originales de Critadel PC: data.win, audiogroup*.dat, options.ini y text_test_0.txt.')
    source = candidates[0].resolve()
    if not source.is_relative_to((root / 'gamedata').resolve()):
        raise ValueError('Ruta de origen fuera de gamedata.')
    items = list(manifest['game'].items())
    for i, (relative, row) in enumerate(items):
        src = source / relative
        if not src.resolve().is_relative_to(source) or src.is_symlink() or not src.is_file():
            raise ValueError('Falta el archivo original ' + relative)
        if src.stat().st_size != row['size'] or digest(src) != row['sha256']:
            raise ValueError('La edicion de Windows no coincide: ' + relative)
        if i % 8 == 0:
            status(4 + int(30 * i / len(items)), 'VERIFICANDO ORIGINALES', f'{i}/{len(items)} ARCHIVOS')
    return source


def fetch_runner(root, work, manifest):
    path = TOOLS / 'runner-libs.zip'
    if not path.is_file() or digest(path) != manifest['runner']['runtime_sha256']:
        raise ValueError('Reinstala el adaptador. Faltan las bibliotecas ARM64 verificadas.')
    return path, None


def _stream_patch_read(pf, dec, buf, pos, need):
    """Ensure buf has at least `need` unread bytes starting at `pos`."""
    while len(buf) - pos < need:
        if pos > 0:
            del buf[:pos]
            pos = 0
        raw = pf.read(262144)
        if not raw:
            tail = dec.flush()
            if tail:
                buf.extend(tail)
            break
        out = dec.decompress(raw)
        if out:
            buf.extend(out)
    return pos


def write_optimized_game(data_win_path, target, patch_path=None):
    """Apply zlib <II copy/insert delta directly from original data.win via mmap (low RAM)."""
    if patch_path is None:
        patch_path = TOOLS / 'opt_v5.patch'
    dec = zlib.decompressobj()
    buf = bytearray()
    pos = 0
    result = hashlib.sha256()
    written = 0
    copy_chunk = 1 << 20
    with data_win_path.open('rb') as sf, mmap.mmap(sf.fileno(), 0, access=mmap.ACCESS_READ) as mm, patch_path.open('rb') as pf:
        slen = len(mm)
        while True:
            pos = _stream_patch_read(pf, dec, buf, pos, 8)
            avail = len(buf) - pos
            if avail == 0:
                break
            if avail < 8:
                raise ValueError('Parche de optimizacion v5 truncado.')
            offset, length = struct.unpack_from('<II', buf, pos)
            pos += 8
            if offset == 0xffffffff:
                rem = length
                while rem > 0:
                    take = min(rem, copy_chunk)
                    pos = _stream_patch_read(pf, dec, buf, pos, take)
                    if len(buf) - pos < take:
                        raise ValueError('Parche de optimizacion v5 incompleto.')
                    chunk = memoryview(buf)[pos:pos + take]
                    target.write(chunk)
                    result.update(chunk)
                    chunk.release()
                    pos += take
                    rem -= take
            else:
                if offset + length > slen:
                    raise ValueError('Rango de copia invalido en opt_v5.patch.')
                cur = offset
                end = offset + length
                while cur < end:
                    nxt = min(cur + copy_chunk, end)
                    chunk = memoryview(mm)[cur:nxt]
                    target.write(chunk)
                    result.update(chunk)
                    chunk.release()
                    cur = nxt
            written += length
    if written != EXPECTED_DROID_SIZE or result.hexdigest() != EXPECTED_DROID_SHA:
        raise ValueError('La verificacion de la receta optimizada v5 ha fallado.')


def install(root, manifest):
    if ready(root, manifest['recipe']):
        if cleanup.pending(root):
            if not ready(root, manifest['recipe'], full=True):
                raise ValueError('La instalacion requiere verificacion.')
            cleanup.finish(root, verified=True)
        status(100, 'DATOS YA PREPARADOS', '', 1)
        return

    work = root / '.preparacion'
    if work.is_symlink():
        raise ValueError('La preparacion no puede ser un enlace.')
    work.mkdir(exist_ok=True)
    if shutil.disk_usage(root).free < manifest['minimum_free_bytes']:
        raise ValueError('Espacio insuficiente para preparar Critadel PC. Consulta VERSION REQUERIDA.txt.')

    source = locate_original(root, manifest)
    consumed = [source / name for name in manifest['game']]
    if os.name == 'posix':
        cleanup.store(root, cleanup.capture(root, consumed))

    runner_apk, local_runner = fetch_runner(root, work, manifest)
    if local_runner is not None:
        consumed.append(local_runner)
        if os.name == 'posix':
            cleanup.store(root, cleanup.capture(root, consumed))

    stage = work / 'game'
    if stage.exists():
        shutil.rmtree(stage)
    lib_dir = stage / 'lib/arm64-v8a'
    lib_dir.mkdir(parents=True)

    status(56, 'EXTRAYENDO BIBLIOTECAS ARM64')
    for base_lib in ('libm.so', 'libcompiler_rt.so'):
        shutil.copyfile(ROOT / 'lib/arm64-v8a' / base_lib, lib_dir / base_lib)

    apk_out = stage / 'game.apk'
    status(64, 'OPTIMIZANDO Y EMPAQUETANDO CRITADEL', 'RECETA V5 (60 FPS, VBO, ZERO-FBO Y FULLSCREEN)')
    with zipfile.ZipFile(runner_apk, 'r') as src_z, zipfile.ZipFile(apk_out, 'w', compression=zipfile.ZIP_STORED, compresslevel=1) as dst_z:
        for rel_lib, expected_sha in manifest['runner']['libs'].items():
            blob = src_z.read(rel_lib)
            if hashlib.sha256(blob).hexdigest() != expected_sha:
                raise ValueError('Biblioteca del runner no coincide: ' + rel_lib)
            dst_z.writestr(rel_lib, blob)
            bn = Path(rel_lib).name
            if bn != 'libyoyo.so':
                (lib_dir / bn).write_bytes(blob)
        items = list(manifest['game'].keys())
        for i, rel in enumerate(items):
            if rel == 'data.win':
                if digest(source / rel) != EXPECTED_DATA_WIN_SHA:
                    raise ValueError('El archivo data.win no coincide con Critadel v1.1.007b.')
                _gd_zi = zipfile.ZipInfo('assets/game.droid')
                _gd_zi.compress_type = zipfile.ZIP_DEFLATED
                with dst_z.open(_gd_zi, 'w') as output:
                    write_optimized_game(source / rel, output)
            else:
                dst_z.write(source / rel, 'assets/' + rel)
            if i % 8 == 0:
                status(68 + int(20 * i / len(items)), 'EMPAQUETANDO DATOS DE CRITADEL', f'{i}/{len(items)} ARCHIVOS')

    with zipfile.ZipFile(apk_out, 'r') as chk:
        if chk.testzip() is not None:
            raise ValueError('El paquete game.apk generado esta incompleto.')

    gml_cfg = json.loads((ROOT / 'gmloader.json').read_text(encoding='utf-8'))
    gml_cfg['apk_path'] = 'game.apk'
    gml_cfg['save_dir'] = '../userdata'
    gml_cfg['shader_dir'] = '../shaders'
    write_atomic(stage / 'gmloader.json', json.dumps(gml_cfg, indent=2) + '\n')

    game = root / 'game'
    if game.exists():
        raise ValueError('game existe pero no pasa la verificacion. Conserva userdata y retira solo game para reinstalar.')

    status(92, 'VERIFICANDO INSTALACION FINAL')
    files = {}
    for p in stage.rglob('*'):
        if p.is_file():
            st = p.stat()
            files[p.relative_to(stage).as_posix()] = {'size': st.st_size, 'mtime_ns': st.st_mtime_ns, 'sha256': digest(p)}
    write_atomic(stage / 'installed.json', json.dumps({'recipe': manifest['recipe'], 'files': files}))
    stage.rename(game)

    if cleanup.pending(root):
        if not ready(root, manifest['recipe'], full=True):
            raise ValueError('La instalacion no paso la verificacion final; se conservan los originales.')
        cleanup.finish(root, verified=True)
    if not work.resolve().is_relative_to(root.resolve()) or work.is_symlink():
        raise ValueError('Ruta temporal no valida.')
    shutil.rmtree(work)
    status(100, 'INSTALACION COMPLETA', 'ABRIENDO CRITADEL PC', 1)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--root', type=Path, default=ROOT)
    p.add_argument('--check', action='store_true')
    args = p.parse_args()
    root = args.root.resolve()
    manifest = json.loads((TOOLS / 'inputs.json').read_text(encoding='utf-8'))
    if args.check:
        return 0 if ready(root, manifest['recipe']) and not cleanup.pending(root) else 4
    install(root, manifest)
    return 0


if __name__ == '__main__':
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(130))
    try:
        sys.exit(main())
    except Exception as e:
        status(0, 'INSTALACION PENDIENTE', str(e).splitlines()[0], -1)
        sys.exit(2)
