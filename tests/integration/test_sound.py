import os
import struct
import tempfile
import time
from harness import Machine, check
import harness


def capture(path):
    try:
        raw = open(path, "rb").read()[44:]
    except FileNotFoundError:
        return []
    count = len(raw) // 4
    return list(struct.unpack("<%dh" % (count * 2), raw[:count * 4]))[::2]


def tone(samples, rate=44100):
    loud = [i for i, v in enumerate(samples) if abs(v) > 800]
    if not loud:
        return 0, 0.0, 0
    seg = samples[loud[0]:loud[-1]]
    crossings = sum(1 for a, b in zip(seg, seg[1:]) if a < 0 <= b)
    return crossings * rate / max(1, len(seg)), len(seg) / rate, max(abs(v) for v in seg)


def machine(wav):
    saved = list(harness.EXTRA)
    harness.EXTRA[:] = saved + ["-audiodev", "wav,id=snd0,path=" + wav, "-device", "ich9-intel-hda",
                                "-device", "hda-output,audiodev=snd0"]
    m = Machine()
    harness.EXTRA[:] = saved
    return m


def run():
    work = tempfile.mkdtemp(prefix="x86_64-os-sound-")
    wav = os.path.join(work, "tone.wav")
    m = machine(wav)
    try:
        ok = m.boot()
        check("sound: boots with an HD Audio controller", ok)
        check("sound: the driver finds the codec and an output",
              "[OK] Sound: HD Audio codec 1af4:0012, line out" in m.log(), m.log()[-800:])
        out = m.output("play --tone 440 1500", 60)
        check("sound: play makes a 440 Hz tone", "440 Hz tone for 1500 ms" in out and "[exit" not in out, out)
        time.sleep(1)
        out = m.output("play /etc/motd")
        check("sound: play refuses a file that is not WAV", "not a WAV file" in out, out)
    finally:
        m.stop()
    hz, seconds, peak = tone(capture(wav))
    check("sound: the speaker output is a %d Hz tone" % round(hz), 430 <= hz <= 450, "%.1f Hz" % hz)
    check("sound: the tone lasts about 1.5 seconds", 1.2 <= seconds <= 1.8, "%.2f s" % seconds)
    check("sound: the tone is loud and not clipped", 8000 <= peak <= 20000, "peak %d" % peak)
    wav = os.path.join(work, "chime.wav")
    m = machine(wav)
    try:
        ok = m.boot()
        out = m.output("play /usr/share/sounds/chime.wav", 60)
        check("sound: play reads a mono 22 kHz WAV file", ok and "22050 Hz, 16-bit, mono" in out, out)
        time.sleep(1)
    finally:
        m.stop()
    samples = capture(wav)
    hz, seconds, peak = tone(samples)
    check("sound: the chime is resampled and played at the right pitch", 850 <= hz <= 1350 and 0.4 <= seconds <= 0.7,
          "%.1f Hz, %.2f s" % (hz, seconds))
    m = Machine()
    try:
        m.boot()
        out = m.output("play --tone 440 100")
        check("sound: play explains when there is no sound device", "no sound device" in out, out)
    finally:
        m.stop()
