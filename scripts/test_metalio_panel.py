"""Run the pinned SDK's recording display harness against our generated driver."""
from pathlib import Path
import subprocess
import sys
import tempfile

driver = Path(sys.argv[1]).read_text()
assert "esp_timer_create(&timerArgs" not in driver
sdk = Path("freeink-sdk/libs/display/FreeInkDisplay")
test = (sdk / "test/host/run_epdiy_sleep.py").read_text()
# Model the unarmed timer. Each successful refresh must power down in the same call.
test = test.replace("g_powerOffTimer=(void*)1", "g_powerOffTimer=nullptr")
test = test.replace('calls=="+D" && selected', 'calls=="+D-" && !g_powered && selected')
test = test.replace('assert(calls=="D-" && !g_powered);', """
 assert(calls=="+D-" && !g_powered);
 calls.clear(); selected=nullptr;
 assert(drawFront(Draw::Gc16Reinforced));
 assert(calls=="+D-" && selected==&MY_WAVEFORM && !g_powered && g_deepInk);
 """)
assert "selected==&MY_WAVEFORM && !g_powered" in test
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "src/driver").mkdir(parents=True)
    (root / "src/driver/EpdiyDriver.cpp").write_text(driver)
    harness = root / "test/host/run_epdiy_sleep.py"
    harness.parent.mkdir(parents=True)
    harness.write_text(test)
    subprocess.run([sys.executable, str(harness)], check=True)
