"""Publish person detections from the Pi webcam and USB Coral."""

import argparse
from pathlib import Path
import signal
import time

import cv2
import numpy as np
import tflite_runtime.interpreter as tflite

from occupancy_state import (
    DEFAULT_CONFIDENCE_THRESHOLD,
    publish_occupancy,
    read_confidence_threshold,
)

MODEL_PATH = "ssd_mobilenet_v2_coco_quant_postprocess_edgetpu.tflite"
PERSON_CLASS_ID = 0

# A camera that misses a few frames must not cost the published sample:
# occupancy_state discards one older than five seconds, and giving up here
# unlinks it and stops the process.
FRAME_RETRY_BUDGET_SECONDS = 2.0
FRAME_RETRY_DELAY_SECONDS = 0.2


def detect(state, threshold_file):
    delegate = tflite.load_delegate("libedgetpu.so.1")
    interpreter = tflite.Interpreter(
        model_path=MODEL_PATH, experimental_delegates=[delegate]
    )
    interpreter.allocate_tensors()
    input_tensor = interpreter.get_input_details()[0]
    outputs = interpreter.get_output_details()
    _, height, width, _ = input_tensor["shape"]

    previous = None
    frame_deadline = None
    cap = cv2.VideoCapture(0)
    try:
        while True:
            ok, frame = cap.read()
            if not ok:
                now = time.monotonic()
                if frame_deadline is None:
                    frame_deadline = now + FRAME_RETRY_BUDGET_SECONDS
                elif now >= frame_deadline:
                    raise RuntimeError("Could not read a frame from /dev/video0")
                time.sleep(FRAME_RETRY_DELAY_SECONDS)
                continue
            frame_deadline = None
            resized = cv2.resize(frame, (width, height))
            rgb = cv2.cvtColor(resized, cv2.COLOR_BGR2RGB)
            interpreter.set_tensor(input_tensor["index"], np.expand_dims(rgb, axis=0))
            interpreter.invoke()
            classes = interpreter.get_tensor(outputs[1]["index"])[0]
            scores = interpreter.get_tensor(outputs[2]["index"])[0]
            threshold = (
                read_confidence_threshold(threshold_file)
                if threshold_file is not None
                else DEFAULT_CONFIDENCE_THRESHOLD
            )
            people = sum(1 for c, s in zip(classes, scores)
                         if int(c) == PERSON_CLASS_ID and s * 1000 >= threshold)
            if state is not None:
                publish_occupancy(state, people > 0)
            current = (people, threshold)
            if current != previous:
                print(
                    f"Occupied: {people > 0} | Headcount: {people} | "
                    f"Minimum confidence: {threshold / 10:.1f}%",
                    flush=True,
                )
                previous = current
    finally:
        cap.release()


def stop(_signum, _frame):
    raise SystemExit(0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--occupancy-file", type=Path, help="publish each inference here")
    parser.add_argument(
        "--confidence-threshold-file", type=Path,
        help="read the Modbus-configured confidence threshold from here",
    )
    args = parser.parse_args()
    state = args.occupancy_file
    signal.signal(signal.SIGTERM, stop)
    if state is not None:
        publish_occupancy(state, None)
    try:
        detect(state, args.confidence_threshold_file)
    finally:
        if state is not None:
            publish_occupancy(state, None)
