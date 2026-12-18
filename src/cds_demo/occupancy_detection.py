"""Publish person detections from the Pi webcam and USB Coral."""

import argparse
from pathlib import Path
import signal

import cv2
import numpy as np
import tflite_runtime.interpreter as tflite

from occupancy_state import publish_occupancy

MODEL_PATH = "ssd_mobilenet_v2_coco_quant_postprocess_edgetpu.tflite"
CONFIDENCE_THRESHOLD = 0.5
PERSON_CLASS_ID = 0


def detect(state):
    delegate = tflite.load_delegate("libedgetpu.so.1")
    interpreter = tflite.Interpreter(
        model_path=MODEL_PATH, experimental_delegates=[delegate]
    )
    interpreter.allocate_tensors()
    input_tensor = interpreter.get_input_details()[0]
    outputs = interpreter.get_output_details()
    _, height, width, _ = input_tensor["shape"]

    previous = None
    cap = cv2.VideoCapture(0)
    try:
        while True:
            ok, frame = cap.read()
            if not ok:
                raise RuntimeError("Could not read a frame from /dev/video0")
            resized = cv2.resize(frame, (width, height))
            rgb = cv2.cvtColor(resized, cv2.COLOR_BGR2RGB)
            interpreter.set_tensor(input_tensor["index"], np.expand_dims(rgb, axis=0))
            interpreter.invoke()
            classes = interpreter.get_tensor(outputs[1]["index"])[0]
            scores = interpreter.get_tensor(outputs[2]["index"])[0]
            people = sum(1 for c, s in zip(classes, scores)
                         if int(c) == PERSON_CLASS_ID and s >= CONFIDENCE_THRESHOLD)
            if state is not None:
                publish_occupancy(state, people > 0)
            if people != previous:
                print(f"Occupied: {people > 0} | Headcount: {people}", flush=True)
                previous = people
    finally:
        cap.release()


def stop(_signum, _frame):
    raise SystemExit(0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--occupancy-file", type=Path, help="publish each inference here")
    state = parser.parse_args().occupancy_file
    signal.signal(signal.SIGTERM, stop)
    if state is not None:
        publish_occupancy(state, None)
    try:
        detect(state)
    finally:
        if state is not None:
            publish_occupancy(state, None)
