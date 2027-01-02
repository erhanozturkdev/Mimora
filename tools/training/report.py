"""What the trainer tells Mimora: one JSON object on each line of the standard output."""

import json
import sys
import time


class TrainingError(Exception):
    """A reason to stop that the user can do something about."""

    def __init__(self, code, detail=""):
        super().__init__(f"{code}: {detail}")
        self.code = code
        self.detail = detail


class Reporter:
    """`planned` holds the expected seconds of every stage, in their order."""

    def __init__(self, planned):
        # Libraries print whatever they like. Only the lines written here may reach Mimora.
        self.output = sys.stdout
        sys.stdout = sys.stderr
        self.planned = dict(planned)
        self.current = None
        self.started = time.monotonic()
        self.first = None  # time and progress when the current stage really got going
        self.last = 0.0
        self.highest = 0.0

    def send(self, event, **values):
        self.output.write(json.dumps({"event": event, **values}, allow_nan=False) + "\n")
        self.output.flush()

    def stage(self, name):
        self.current = name
        self.first = None
        self.send("stage", stage=name)
        print(f"--- {name}", file=sys.stderr, flush=True)
        self.last = 0.0
        self.progress(0.0)

    def progress(self, done):
        """`done` is the finished part of the current stage, 0 to 1. At most one line a second."""
        now = time.monotonic()
        if done > 0 and not self.first:
            self.first = now, done
        if now - self.last < 1.0:
            return
        self.last = now
        left = self.planned[self.current] * (1 - done)
        if self.first and done - self.first[1] > 0.05:
            left = (now - self.first[0]) * (1 - done) / (done - self.first[1])
        stages = list(self.planned)
        left += sum(self.planned[s] for s in stages[stages.index(self.current) + 1 :])
        spent = now - self.started
        self.highest = max(self.highest, spent / (spent + left))
        self.send("progress", progress=round(self.highest, 4), seconds_left=round(left))
