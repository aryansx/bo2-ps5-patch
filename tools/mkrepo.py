#!/usr/bin/env python3
"""mkrepo.py VERSION DATE : write repo.json and icons.json for PS5 Payload Manager from out/*.elf"""
import base64, hashlib, json, pathlib, sys
ver, date = sys.argv[1:3]
top = pathlib.Path(__file__).resolve().parent.parent
gh, raw = "https://github.com/aryansx/bo2-ps5-patch", "https://raw.githubusercontent.com/aryansx/bo2-ps5-patch/main"
items = [  # id, name, big text, small text, accent, description
    ("bo2-patch4k60", "Black Ops 2 4K/60", "4K", "60 FPS", "#f58220", "Campaign and Zombies at 4K, 60 fps. Send before starting a mode. Do not run two BO2 patches at once."),
    ("bo2-patch1440p60", "Black Ops 2 1440p/60", "1440p", "60 FPS", "#f58220", "Campaign and Zombies at 1440p, 60 fps. Send before starting a mode. Do not run two BO2 patches at once."),
    ("bo2-patch1440p120", "Black Ops 2 1440p/120 (beta)", "1440p", "120 FPS", "#f58220", "Campaign and Zombies at 1440p, up to 120 fps. Needs firmware 14.42 and a 120 Hz display. Send before starting a mode. Do not run two BO2 patches at once."),
    ("bo2-stop", "Black Ops 2 Patch Stop", "STOP", "PATCH", "#c8c8c8", "Stops a running Black Ops 2 patch so you can switch to another one."),
]
icons, out = {}, []
for key, name, big, small, col, desc in items:
    size = {2: 54, 4: 42, 5: 38}[len(big)]
    svg = (f"<svg xmlns='http://www.w3.org/2000/svg' width='128' height='128'><rect width='128' height='128' rx='24' fill='#17181a'/>"
           f"<rect x='0' y='88' width='128' height='4' fill='{col}'/><g font-family='Arial,Helvetica,sans-serif' font-weight='bold' text-anchor='middle'>"
           f"<text x='64' y='26' font-size='16' fill='#9a9da3'>BO2</text><text x='64' y='{76 if size > 50 else 70}' font-size='{size}' fill='#fff'>{big}</text>"
           f"<text x='64' y='113' font-size='18' fill='{col}'>{small}</text></g></svg>")
    icons[key] = "data:image/svg+xml;base64," + base64.b64encode(svg.encode()).decode()
    elf = top / "out" / f"{key}.elf"
    out.append({"id": key, "name": name, "filename": elf.name, "url": f"{gh}/releases/download/{ver}/{elf.name}", "description": desc,
                "version": ver, "last_update": date, "category": "Game Patches", "checksum": hashlib.sha256(elf.read_bytes()).hexdigest(),
                "author": "aryansx", "icon_key": key, "details_url": f"{raw}/README.md", "source": gh})
(top / "repo.json").write_text(json.dumps({"name": "Black Ops 2 PS5 Patch", "icons_url": "icons.json", "payloads": out}, indent=2) + "\n")
(top / "icons.json").write_text(json.dumps({"icons": icons}, indent=2) + "\n")
