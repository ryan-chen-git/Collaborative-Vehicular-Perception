"""Check the trajectory output against the project's C packet and crossing code."""

import io
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

from trajectory import FloorFrame, Predictor


def main():
    compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if compiler is None:
        raise SystemExit("Add cc, gcc, or clang to PATH and rerun this check.")

    repo = Path(__file__).resolve().parents[1]

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)

        for name in ("packet.c", "packet.h"):
            shutil.copyfile(repo / "communication" / "common" / name, root / name)

        # Use the same crossing function and buffer sizes as the Pololu.
        source = (repo / "TrajectoryTest" / "TrajectoryTest.lf").read_text(
            encoding="utf-8"
        )
        function = source.split("static inline bool predictedCollision", 1)[1]
        function = function.split("=}", 1)[0]
        constants = [
            line for line in source.splitlines()
            if line.lstrip().startswith(
                ("#define X_BUFFER ", "#define Y_BUFFER ", "#define COLLISION_HORIZON ")
            )
        ]

        program = r"""
#include "packet.h"
#include <math.h>
#include <stdio.h>

CONSTANTS

static inline bool predictedCollisionFUNCTION

int main(void) {
    CvpPeoplePacket in = {.protocol_version = CVP_PROTOCOL_VERSION, .people.count = 1};
    CvpPeoplePacket out;
    CvpPerson *p = &in.people.person[0];
    float x, y, vx, vy, distance, speed;

    while (scanf("%f%f%f%f%f%f", &x, &y, &vx, &vy, &distance, &speed) == 6) {
        unsigned char data[CVP_MAX_PACKET_SIZE];
        size_t size;

        // Radio packets carry whole centimetres and cm/s, with no acceleration.
        p->x_cm = (int16_t)lroundf(x * 100.0f);
        p->y_cm = (int16_t)lroundf(y * 100.0f);
        p->vx_cms = (int16_t)lroundf(vx * 100.0f);
        p->vy_cms = (int16_t)lroundf(vy * 100.0f);

        if (cvp_packet_encode(&in, data, sizeof(data), &size) != CVP_OK ||
            cvp_packet_decode(data, size, &out) != CVP_OK) {
            return 1;
        }

        const CvpPerson *q = &out.people.person[0];
        printf("%d\n", predictedCollision(distance, speed, q->y_cm / 100.0f,
                                          q->vy_cms / 100.0f, 0.0f));
    }
    return 0;
}
"""
        program = program.replace("CONSTANTS", "\n".join(constants))
        program = program.replace("FUNCTION", function)
        (root / "check.c").write_text(program, encoding="utf-8")

        executable = root / ("check.exe" if os.name == "nt" else "check")
        subprocess.run(
            [compiler, "-std=c11", "check.c", "packet.c", "-lm", "-o", str(executable)],
            cwd=root,
            check=True,
        )

        # The robot is 0.4 m from the crossing and reaches it in 2 seconds.
        # Each case gives the pedestrian's starting y, speed along y, and expected result.
        cases = [
            ("crossing together", -0.25, 0.12, True),
            ("already clear on arrival", -0.25, 0.4, False),
            ("waiting at curb", -0.25, 0.0, False),
        ]

        rows = io.StringIO()
        for _, y, vy, _ in cases:
            predictor = Predictor(FloorFrame(0, 0, 0))
            result = predictor.handle({
                "type": "observation",
                "now_ms": 0,
                "observed_ms": 0,
                "pedestrian_id": 1,
                "x": 2.54,
                "y": y,
                "vx": 0,
                "vy": vy,
            })
            pedestrian = result["tracks"][0]["pedestrian"]
            values = [
                pedestrian[field][axis]
                for field in ("position", "velocity")
                for axis in ("x", "y")
            ]
            print(*values, 0.4, 0.2, file=rows)

        run = subprocess.run(
            [str(executable)],
            input=rows.getvalue(),
            text=True,
            capture_output=True,
            check=True,
        )

        actual = run.stdout.splitlines()
        expected = [str(int(conflict)) for _, _, _, conflict in cases]
        if actual != expected:
            raise RuntimeError(f"Expected {expected}, got {actual}")

        for name, _, _, conflict in cases:
            print(name, "->", "conflict" if conflict else "clear")


if __name__ == "__main__":
    main()