"""Writes the wave-line textures of the documentation site (waves.svg, waves-dark.svg,
waves-band.svg). Usage: python3 docs/_ext/make_waves.py docs/_static"""
import math, sys
from pathlib import Path
out = Path(sys.argv[1])
def waves(stroke, peak):
    W, H, N = 1600, 560, 46
    paths = []
    for i in range(N):
        t = i / (N - 1)
        pts = []
        for k in range(0, 41):
            x = -40 + k * (W + 80) / 40
            u = x / W
            y = (H * 0.30 + t * H * 0.42
                 + 70 * math.sin(2 * math.pi * (u * 0.9 + 0.12) + t * 1.4)
                 + 34 * math.sin(2 * math.pi * (u * 1.7 - 0.3) - t * 2.2) * (0.4 + t))
            pts.append((x, y))
        d = f"M{pts[0][0]:.1f},{pts[0][1]:.1f}" + "".join(f" L{x:.1f},{y:.1f}" for x, y in pts[1:])
        a = peak * math.sin(math.pi * t) ** 1.5
        paths.append(f'<path d="{d}" stroke-opacity="{a:.3f}"/>')
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}">'
            f'<g fill="none" stroke="{stroke}" stroke-width="0.8" stroke-linejoin="round">' + "".join(paths) + '</g></svg>')
(out / "waves.svg").write_text(waves("#2f6fc4", 0.20))
(out / "waves-dark.svg").write_text(waves("#6fa0e0", 0.16))
(out / "waves-band.svg").write_text(waves("#bcd6ff", 0.30))
