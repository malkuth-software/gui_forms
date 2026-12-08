"""Figures drawn by docs/user/diagrams/ are put into the page as inline SVG.

A page names a figure as an ordinary image (``![What it shows](diagrams/x.svg)``).
In HTML builds this extension replaces each such image with the SVG itself,
inside ``<figure class="gf-figure">``, so that the figure

- takes the site's fonts (the generator's own font names are removed);
- takes the site's colors in light and dark mode: every color the figures
  use becomes a class (``gff-1f2328`` for a fill, ``gfs-1f2328`` for a
  stroke), and ``_static/gf_figures.css``, written at each build, gives each
  class its drawn color in light mode and a counterpart in dark mode with
  the same hue and the lightness turned over;
- sits on the figure panel instead of its own white background;
- fits the text column, and opens full screen when clicked
  (``_static/gf_figure_zoom.js``).

The image's alt text becomes the SVG's accessible name. Element ids are
prefixed per figure, so two figures on one page do not share a marker.
"""
from __future__ import annotations

import html
import math
import re
from pathlib import Path

from docutils import nodes
from sphinx.transforms.post_transforms import SphinxPostTransform

FIGURE_FOLDER = "diagrams/"
HEX = re.compile(r'(fill|stroke)="(#[0-9a-fA-F]{6})"')
COLOR = re.compile(r"#[0-9a-fA-F]{6}\b")


def _linear(channel: float) -> float:
    return channel / 12.92 if channel <= 0.04045 else ((channel + 0.055) / 1.055) ** 2.4


def _gamma(channel: float) -> float:
    channel = min(1.0, max(0.0, channel))
    return 12.92 * channel if channel <= 0.0031308 else 1.055 * channel ** (1 / 2.4) - 0.055


def _to_oklab(hex_color: str) -> tuple[float, float, float]:
    r, g, b = (_linear(int(hex_color[i:i + 2], 16) / 255) for i in (1, 3, 5))
    l = (0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b) ** (1 / 3)
    m = (0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b) ** (1 / 3)
    s = (0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b) ** (1 / 3)
    return (0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
            1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s)


def _from_oklab(lab: tuple[float, float, float]) -> str:
    big_l, a, b = lab
    l = (big_l + 0.3963377774 * a + 0.2158037573 * b) ** 3
    m = (big_l - 0.1055613458 * a - 0.0638541728 * b) ** 3
    s = (big_l - 0.0894841775 * a - 1.2914855480 * b) ** 3
    rgb = (4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
           -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
           -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s)
    return "#" + "".join(f"{round(_gamma(c) * 255):02x}" for c in rgb)


def dark_counterpart(hex_color: str) -> str:
    """The color's dark-mode counterpart: same hue, lightness turned over
    (near-white grounds become the dark panel, near-black ink becomes light
    ink no brighter than the dark text target), chroma a little lower."""
    big_l, a, b = _to_oklab(hex_color.lower())
    chroma = math.hypot(a, b) * 0.85
    hue = math.atan2(b, a)
    turned = 0.96 - 0.78 * big_l
    return _from_oklab((turned, chroma * math.cos(hue), chroma * math.sin(hue)))


def figure_colors(folders: list[Path]) -> list[str]:
    """Every color the figures in `folders` use, lower case, sorted."""
    found: set[str] = set()
    for folder in folders:
        for svg in sorted(folder.glob("*.svg")):
            found.update(c.lower() for c in COLOR.findall(svg.read_text(encoding="utf-8")))
    return sorted(found)


def figures_css(colors: list[str]) -> str:
    """The stylesheet that gives each figure color class its light and dark value."""
    lines = ["/* Written by docs/_ext/gf_figure.py at each build; do not edit. */"]
    for color in colors:
        key = color[1:]
        dark = dark_counterpart(color)
        lines.append(f".gff-{key}{{fill:{color}}}.gfs-{key}{{stroke:{color}}}")
        lines.append(f"html[data-theme=dark] .gff-{key}{{fill:{dark}}}"
                     f"html[data-theme=dark] .gfs-{key}{{stroke:{dark}}}")
    return "\n".join(lines) + "\n"


def inline_svg(text: str, alt: str, prefix: str) -> str:
    """The figure's SVG prepared for the page: no XML declaration, no fixed
    size, no background rectangle, no font names, colors as classes, ids
    prefixed, `alt` as its accessible name."""
    text = re.sub(r"<\?xml[^>]*\?>\s*", "", text)
    text = re.sub(r'<rect width="[\d.]+" height="[\d.]+" fill="#ffffff"\s*/>', "", text, count=1)
    # Code labels keep the monospace face; every other font name gives way to the page's.
    text = re.sub(r'\sfont-family="[^"]*Mono[^"]*"', ' class="gf-mono"', text)
    text = re.sub(r'\s(?:font-family)="[^"]*"', "", text)

    def classify(tag: re.Match[str]) -> str:
        source = tag.group(0)
        classes = [f"gf{'f' if prop == 'fill' else 's'}-{color[1:].lower()}"
                   for prop, color in HEX.findall(source)]
        if not classes:
            return source
        source = HEX.sub("", source)
        if ' class="' in source:
            return source.replace(' class="', f' class="{" ".join(classes)} ', 1)
        return re.sub(r"^<([\w:-]+)", lambda m: f'<{m.group(1)} class="{" ".join(classes)}"', source)

    text = re.sub(r"<[a-zA-Z][^>]*>", classify, text)
    text = re.sub(r'\bid="([^"]+)"', lambda m: f'id="{prefix}-{m.group(1)}"', text)
    text = re.sub(r'url\(#([^)]+)\)', lambda m: f"url(#{prefix}-{m.group(1)})", text)
    text = re.sub(r'href="#([^"]+)"', lambda m: f'href="#{prefix}-{m.group(1)}"', text)
    text = re.sub(r"<svg\b([^>]*)>", lambda m: "<svg" + re.sub(
        r'\s(?:width|height|role|aria-label)="[^"]*"', "", m.group(1)) +
        f' role="img" aria-label="{html.escape(alt, quote=True)}">', text, count=1)
    return text


class InlineFigures(SphinxPostTransform):
    """Replace each image of a figure under diagrams/ with its inline SVG."""

    default_priority = 199
    formats = ("html",)

    def run(self, **kwargs) -> None:
        srcdir = Path(self.app.srcdir)
        count = 0
        for image in list(self.document.findall(nodes.image)):
            uri = str(image.get("uri", ""))
            if FIGURE_FOLDER not in uri or not uri.endswith(".svg"):
                continue
            path = srcdir / uri
            if not path.is_file():
                continue
            alt = str(image.get("alt", "")).strip()
            if not alt:
                raise ValueError(f"{uri}: a figure needs alt text that says what it shows")
            count += 1
            prefix = f"f{count}-{path.stem}"
            markup = (f'<figure class="gf-figure">{inline_svg(path.read_text(encoding="utf-8"), alt, prefix)}'
                      f"</figure>")
            raw = nodes.raw("", markup, format="html")
            parent = image.parent
            if isinstance(parent, nodes.paragraph) and len(parent.children) == 1:
                parent.replace_self(raw)
            elif isinstance(parent, nodes.reference) and isinstance(parent.parent, nodes.paragraph) \
                    and len(parent.parent.children) == 1:
                parent.parent.replace_self(raw)
            else:
                image.replace_self(raw)


def write_figures_css(app) -> None:
    """Write _static/gf_figures.css from every figure folder's colors."""
    srcdir = Path(app.srcdir)
    folders = sorted({p.parent for p in srcdir.glob("**/diagrams/*.svg") if "_build" not in p.parts})
    static = Path(app.outdir) / "_static"
    static.mkdir(parents=True, exist_ok=True)
    (static / "gf_figures.css").write_text(figures_css(figure_colors(folders)), encoding="utf-8")


def setup(app):
    app.add_post_transform(InlineFigures)
    app.connect("builder-inited", write_figures_css)
    app.add_css_file("gf_figures.css")
    app.add_js_file("gf_figure_zoom.js", defer="defer")
    return {"version": "1", "parallel_read_safe": True, "parallel_write_safe": True}
