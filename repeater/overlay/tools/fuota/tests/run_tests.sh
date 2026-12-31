#!/bin/sh
# Host tests for MeshCore FUOTA (no hardware needed). Run from the MeshCore repo root:
#   sh tools/fuota/tests/run_tests.sh
set -e
ROOT=$(pwd)
F=$ROOT/src/helpers/fuota
E=$ROOT/lib/ed25519
T=$ROOT/tools/fuota
W=$(mktemp -d)
echo "work dir: $W"
python3 $T/tests/make_test_images.py $W
python3 $T/fuota_tool.py keygen --key $W/test.key --header $W/fuota_pubkey.h >/dev/null
python3 $T/fuota_tool.py make --key $W/test.key --old $W/old.bin --new $W/new.bin \
        --target T096-RPT --from 100 --to 101 --out $W/c.mcf
python3 $T/fuota_tool.py verify $W/c.mcf --old $W/old.bin --new $W/new.bin
cd $W
for c in $E/*.c; do cc -O2 -w -c -I$E $c -o ed_$(basename $c .c).o; done
cc -O2 -c $F/fuota_patch.c $F/fuota_sha256.c
cc -O2 -I$F -o test_patch $T/tests/test_patch.c fuota_patch.o fuota_sha256.o
c++ -O2 -I$F -I$E -o sim_mesh $T/tests/sim_mesh.cpp $F/FuotaManager.cpp $F/FuotaDirect.cpp fuota_patch.o fuota_sha256.o ed_*.o
./test_patch c.mcf old.bin new.bin 4096
./test_patch c.mcf old.bin new.bin 1
export FUOTA_PUBKEY_HEX=$(python3 -c "
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey as K
from cryptography.hazmat.primitives import serialization as s
k=K.from_private_bytes(bytes.fromhex(open('test.key').read().strip()))
print(k.public_key().public_bytes(s.Encoding.Raw,s.PublicFormat.Raw).hex())")
./sim_mesh c.mcf old.bin new.bin 3 10 1 1 > sim.log; tail -1 sim.log
./sim_mesh c.mcf old.bin new.bin 3 10 1 2 > sim.log; tail -1 sim.log
./sim_mesh c.mcf old.bin new.bin 5 20 7 > sim.log; tail -8 sim.log
# broken new firmware (dead radio): must roll back automatically and not spread
./sim_mesh c.mcf old.bin new.bin 3 10 5 0 bad > sim.log; grep -E 'ROLLED|early boot|trial' sim.log | head -8; tail -1 sim.log
# cross-target relay: a T096 campaign must cross foreign relays (T114, HV4) to a far T096, which
# then installs it, while the relays forward and free their store. Non-zero exit = FAIL (set -e aborts).
FUOTA_NODE_TARGETS="T096-RPT,T114-RPT,HV4-RPT,T096-RPT" ./sim_mesh c.mcf old.bin new.bin 4 10 7 > sim.log
grep -E 'relay node|RELAY SIM' sim.log
# own update offered to a relay, manifest never arrives: the stored campaign must stay marked as foreign
FUOTA_TEST_RELAY_ABORT=1 FUOTA_NODE_TARGETS="T114-RPT" ./sim_mesh c.mcf old.bin new.bin 1 0 3 > sim.log || { cat sim.log; exit 1; }
tail -1 sim.log
# same, with a build number that is not higher than the relayed one: the own update must still be taken
FUOTA_TEST_RELAY_OWN=1 FUOTA_NODE_TARGETS="T114-RPT" ./sim_mesh c.mcf old.bin new.bin 1 0 3 > sim.log || { cat sim.log; exit 1; }
tail -1 sim.log
# "fuota auto ..." acts on an update that is already downloaded
FUOTA_TEST_AUTO=1 ./sim_mesh c.mcf old.bin new.bin 1 0 3 > sim.log || { cat sim.log; exit 1; }
tail -1 sim.log
# interrupted USB load
FUOTA_TEST_LOAD_ABORT=1 ./sim_mesh c.mcf old.bin new.bin 1 0 3 > sim.log || { cat sim.log; exit 1; }
tail -1 sim.log
# ESP32 layout (virtual addresses, 128 pages, 1.4 MB images)
python3 $T/tests/make_test_images.py $W esp >/dev/null
python3 $T/fuota_tool.py make --key $W/test.key --old $W/old_esp.bin --new $W/new_esp.bin \
        --target HV4-RPT --from 100 --to 101 --max-patch 524288 --out $W/esp.mcf | head -2
c++ -O2 -DFUOTA_MAX_PAGES=128 -I$F -I$E -o sim_esp $T/tests/sim_mesh.cpp $F/FuotaManager.cpp $F/FuotaDirect.cpp fuota_patch.o fuota_sha256.o ed_*.o
./sim_esp esp.mcf old_esp.bin new_esp.bin 3 15 3 > sim.log; tail -5 sim.log
echo "ALL TESTS PASSED"
