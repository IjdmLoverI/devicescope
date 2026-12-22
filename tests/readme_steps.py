"""Prints the build steps of the README as a script, so that CI runs exactly what a reader types.

readme_steps.py bat|sh picture.png

Only the last command, which starts the demo, gets two more arguments: it has to end by itself and
leave a picture as the proof."""

import pathlib
import re
import sys

kind, picture = sys.argv[1:]
readme = (pathlib.Path(__file__).parent.parent / "README.md").read_text(encoding="utf-8")
steps = re.search(rf"^```{kind}\n(.*?)^```", readme, re.MULTILINE | re.DOTALL)[1].splitlines()
if not steps[-1].endswith(" --demo"):
    sys.exit("The last step must start the demo")
steps[-1] += f' --after 5 --screenshot "{picture}"'
stop = "if errorlevel 1 exit /b 1" if kind == "bat" else ""
print("set -ex" if kind == "sh" else "@echo on")
for step in steps:
    print(step)
    if stop:
        print(stop)
