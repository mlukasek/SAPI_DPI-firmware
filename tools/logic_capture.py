"""Timed capture of all 16 channels of the Saleae Logic Pro 16 through the Logic 2 automation API (port 10430).

    from logic_capture import capture
    c = capture('work/cap_55', seconds=0.003)
    c.edges[ch] = [(t, level), ...], c.init[ch] = level at t = 0 (start of the capture)

Logic 2 must be running with 'Enable automation' on. Needs: pip install logic2-automation
"""
import csv
import os

from saleae import automation


class Capture:
    pass


def capture(out, seconds=0.003, rate=125_000_000, threshold=3.3, channels=range(16)):
    out = os.path.abspath(out)          # Logic 2 resolves relative paths against its own folder
    os.makedirs(out, exist_ok=True)
    chans = list(channels)
    with automation.Manager.connect(port=10430) as m:
        dev = m.get_devices()[0]
        dcfg = automation.LogicDeviceConfiguration(enabled_digital_channels=chans, digital_sample_rate=rate,
                                                   digital_threshold_volts=threshold)
        ccfg = automation.CaptureConfiguration(capture_mode=automation.TimedCaptureMode(duration_seconds=seconds))
        with m.start_capture(device_id=dev.device_id, device_configuration=dcfg,
                             capture_configuration=ccfg) as cap:
            cap.wait()
            cap.export_raw_data_csv(directory=out, digital_channels=chans)
    return load(out, chans)


def load(out, chans=range(16)):
    chans = list(chans)
    with open(os.path.join(out, 'digital.csv')) as f:
        r = csv.reader(f)
        next(r)
        first = next(r)
        t0 = float(first[0])
        level = [int(x) for x in first[1:]]
        c = Capture()
        c.init = {k: level[i] for i, k in enumerate(chans)}
        c.edges = {k: [] for k in chans}
        for row in r:
            t = float(row[0]) - t0
            for i, k in enumerate(chans):
                v = int(row[i + 1])
                if v != level[i]:
                    level[i] = v
                    c.edges[k].append((t, v))
    c.end = t
    return c


def level_at(c, ch, t):
    """Level of channel ch at time t."""
    v = c.init[ch]
    for te, ve in c.edges[ch]:
        if te > t:
            break
        v = ve
    return v


def lows(c, ch):
    """Low pulses (start, end) of channel ch, complete inside the capture."""
    out, start = [], None
    for t, v in c.edges[ch]:
        if v == 0:
            start = t
        elif start is not None:
            out.append((start, t))
            start = None
    return out
