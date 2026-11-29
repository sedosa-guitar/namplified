"""Run the capture and trainer smoke test with the official NAM 48 kHz input WAV."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tests", type=Path, help="Built NAMplifiedTests executable")
    parser.add_argument("python", type=Path, help="Python from the configured local NAM trainer")
    parser.add_argument("reference", type=Path, help="Official NAM trainer input WAV")
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="nam-capture-smoke-", dir=args.tests.resolve().parent))
    home = root / "home"
    home.mkdir()
    shutil.copyfile(args.reference, root / "official.wav")
    env = dict(os.environ, CFFIXED_USER_HOME=str(home), NAM_CAPTURE_SMOKE_ROOT=str(root))
    tests = [str(args.tests.resolve())]
    subprocess.run(tests + ["nam_capture_fixture", str(home)], env=env, check=True)
    header = (Path(__file__).resolve().parents[1] / "Source/NAMLocalTrainer.h").read_text()
    code = header.split('trainingCode = R"py(', 1)[1].split(')py"', 1)[0]
    command = [str(args.python.absolute()), "-I", "-u", "-c"]
    capture = root / "NAM Capture"
    cancelled = root / "cancelled"
    cancelled.mkdir()
    with subprocess.Popen(command + [code, str(capture), str(cancelled)]) as attempt:
        deadline = time.monotonic() + 90
        while not (cancelled / "phase").exists() and attempt.poll() is None and time.monotonic() < deadline:
            time.sleep(0.1)
        if attempt.poll() is not None or not (cancelled / "phase").exists():
            if attempt.poll() is None:
                attempt.kill()
            raise RuntimeError(f"Trainer did not reach validation. See {cancelled / 'training.log'}")
        attempt.kill()
        attempt.wait()
    assert not (cancelled / "Capture.nam").exists()

    # Keep the actual trainer, dataset validation, fit and export while bounding
    # the number of batches in this transport and compatibility smoke test.
    code = code.replace("        from nam.train.core import validate_data, train", """        from nam.train.core import validate_data, train
        import pytorch_lightning
        original_trainer = pytorch_lightning.Trainer
        pytorch_lightning.Trainer = lambda **opts: original_trainer(limit_train_batches=3, limit_val_batches=2, **opts)""")
    code = code.replace("silent=True, local=True)", "silent=True, local=True, epochs=1)")
    run = root / "run"
    run.mkdir()
    subprocess.run(command + [code, str(capture), str(run)], check=True, timeout=180)
    subprocess.run(tests + ["nam_capture_trained", str(home)], env=env, check=True)
    print(f"Capture, cancellation, retry, training, render, and rig reload passed. Artifacts: {root}")


if __name__ == "__main__":
    main()
