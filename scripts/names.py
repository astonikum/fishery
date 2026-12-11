"""Generate the v1 name table. Keep the existing index order for v1 fish."""
from pathlib import Path

prefixes = """Amber Aqua Ash Azure Berry Blue Brine Bronze Bubble Cerulean Chalk Cherry Cinder Citrine Cloud Clover Cobalt Copper Coral Cosmic Crimson Crystal Dawn Dusk Ember Fern Flint Fog Frost Ginkgo Glass Gold Haze Honey Ice Indigo Ink Iris Ivory Jade Kelp Lapis Lemon Lilac Lime Lunar Maple Marble Marigold Mauve Mint Mist Moss Night Ochre Olive Onyx Opal Orchid Peach Pearl Pewter Pine Plum Pollen Quartz Rain Reed Rose Ruby Rust Sable Sage Salt Sand Scarlet Shadow Silver Sky Slate Smoke Snow Soda Solar Spruce Steel Stone Teal Thyme Tide Topaz Umber Violet Walnut Wave Willow Wine Wisp Yarrow Zinc""".split()
suffixes = "Fin Ray Dart Flick Glow Drift Ripple Dot Spark Scout".split()
names = [a + " " + b for a in prefixes for b in suffixes]
assert len(names) == len(set(names)) == 1000
target = Path(__file__).resolve().parents[1] / "Sources/FishCore/names.inc"
target.write_text("".join(f'    "{name}",\n' for name in names), encoding="utf-8")
