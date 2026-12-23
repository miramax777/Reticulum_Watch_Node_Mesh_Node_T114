"""Compile the actual patched SMP fragment and check wire/internal mask separation."""
from pathlib import Path
import subprocess
import tempfile


root = Path(__file__).resolve().parents[1]
source = (root / '.build/zephyr-work/zephyr/subsys/bluetooth/host/smp.c').read_text()
start = source.index('static uint8_t smp_pairing_req(')
start = source.index('\tsmp->local_dist = rsp->resp_key_dist;', start)
end = source.index('\tatomic_set_bit(smp->flags, SMP_FLAG_PAIRING);', start)
fragment = source[start:end]
assert 'CONFIG_APP_SC_ENCKEY_COMPAT' in fragment

harness = r'''
#include <assert.h>
#include <stdint.h>
#define IS_ENABLED(x) (x)
#define SMP_FLAG_SC 0
#define SMP_FLAG_BOND 1
#define BT_SMP_DIST_ENC_KEY 1
#define atomic_test_bit(flags, bit) ((flags) & (1u << (bit)))
struct features { uint8_t io, auth, size, init_key_dist, resp_key_dist; };
struct context { unsigned flags; uint8_t local_dist, remote_dist; };
static void apply(struct context *smp, struct features *rsp, const struct features *req)
{
FRAGMENT
}
int main(void)
{
    for (unsigned flags = 0; flags < 4; flags++) {
        for (unsigned init = 0; init < 256; init++) {
            for (unsigned resp = 0; resp < 256; resp++) {
                struct features req = {1, 0x0d, 16, init, resp};
                /* Masks after the normal SC capability/bond negotiation. */
                unsigned i = (flags & 2) ? init & 2 : 0;
                unsigned r = (flags & 2) ? resp & 2 : 0;
                struct features rsp = {2, 0x0d, 16, i, r};
                struct context smp = {flags, 0, 0};
                apply(&smp, &rsp, &req);
                unsigned enabled = CONFIG_APP_SC_ENCKEY_COMPAT && flags == 3;
                assert(rsp.init_key_dist == (i | (enabled ? init & 1 : 0)));
                assert(rsp.resp_key_dist == (r | (enabled ? resp & 1 : 0)));
                assert(smp.local_dist == r && smp.remote_dist == i);
                assert(smp.flags == flags);
                assert(rsp.io == 2 && rsp.auth == 0x0d && rsp.size == 16);
            }
        }
    }
}
'''.replace('FRAGMENT', fragment)

with tempfile.TemporaryDirectory(prefix='sc-enckey-', dir=root / '.build') as tmp:
    cfile = Path(tmp) / 'test.c'
    exe = Path(tmp) / 'test'
    cfile.write_text(harness)
    for enabled in (0, 1):
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined',
                        f'-DCONFIG_APP_SC_ENCKEY_COMPAT={enabled}', str(cfile),
                        '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
print('OK: EncKey wire masks, unchanged internal masks, SC/bond guards and disabled build')
