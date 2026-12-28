"""Makes a tiny CV voicebank with espeak-ng, only for running the tests."""
import pathlib, struct, subprocess, sys, wave
out = pathlib.Path(sys.argv[1]); (out / "sub").mkdir(parents=True, exist_ok=True)
rows = []
for kana, ph in {"さ": "sa", "く": "ku", "ら": "la", "あ": "a", "め": "me", "の": "no"}.items():
    f = out / "sub" / (kana + ".wav")
    subprocess.run(["espeak-ng", "-v", "ja", "-s", "60", "-p", "60", "-w", str(f), kana + {"a": "あ", "u": "う", "e": "え", "o": "お"}[ph[-1]]], check=True)
    w = wave.open(str(f)); n = w.getnframes(); r = w.getframerate()
    a = [abs(x) for x in struct.unpack(f"<{n}h", w.readframes(n))]
    top = max(a); first = next(i for i, x in enumerate(a) if x > top * .03); last = n - next(i for i, x in enumerate(reversed(a)) if x > top * .2)
    ms = lambda i: round(1000 * i / r, 1)
    pre = {"さ": 130, "く": 60, "ら": 50, "あ": 10, "め": 60, "の": 60}[kana]
    rows.append(f"{kana}.wav={kana},{ms(first)},{pre+60},{-(ms(last-first)-40)},{pre},{min(20, pre/2)}")
(out / "sub" / "oto.ini").write_bytes("\r\n".join(rows).encode("cp932"))
(out / "character.txt").write_bytes("name=テスト\r\n".encode("cp932"))
print("\n".join(rows))
