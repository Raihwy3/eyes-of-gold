"""Generate the actual console DSP cache on host, then verify recovery and reuse."""
import subprocess
import tempfile
from pathlib import Path
import build
import build_probe
from native_fixture import canonical_rom


def generate(out, flags, env):
    import console_asset_recipe
    console_asset_recipe.generate()
    tool = out/'dsp-cache'
    build_probe.run(['gcc',*flags,'-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                     '-I'+str(build.BUILD/'include'),build.TARGET/'src/native_convert.c',
                     build.TARGET/'src/native_dsp_adpcm.c',build.TARGET/'tests/dsp_cache_host.c',
                     '-o',tool])
    with tempfile.TemporaryDirectory(dir=out) as name:
        folder = Path(name)
        bank = folder/'native-audio.dsp'
        cart = folder/'native-cart.bin'
        image = canonical_rom(build.ROOT/'local/roms/GoldenEye.n64')
        def run(expected=0, **options):
            result = subprocess.run([tool,folder],env={**env,**options},timeout=60)
            assert result.returncode == expected and not list(folder.glob('*.tmp'))
        run(1)
        image[100] ^= 1
        cart.write_bytes(image)
        run(1)
        image[100] ^= 1
        cart.write_bytes(image)
        bank.write_bytes(b'old')
        run(2,CANCEL_DSP='1')
        assert bank.read_bytes() == b'old'
        run()
        data = bank.read_bytes()
        assert len(data)==1410792
        reference = build.BUILD/'dsp-probe/native-audio.dsp'
        if reference.exists():
            assert data==reference.read_bytes()
        stamp = bank.stat().st_mtime_ns
        run(CANCEL_DSP='1')
        assert bank.stat().st_mtime_ns==stamp
        bank.write_bytes(data[:-1]+bytes([data[-1]^1]))
        run()
        assert bank.read_bytes()==data
        target=out/'native-audio.dsp'
        target.write_bytes(data)
        print('PASS DSP bank generation, cartridge rejection, cancellation, reuse and corruption repair')
        return target
