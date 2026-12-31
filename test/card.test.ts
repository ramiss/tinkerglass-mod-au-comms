// The card and the readings it shows (hud.h, kbps.h). Runs from a tinkerglass checkout (mods-external/<this mod>).
import { execFileSync } from "node:child_process";
import { rmSync, statSync } from "node:fs";
import assert from "node:assert/strict";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { hostC } from "../../../host/testing.ts";
import { tmpDir } from "../../../host/leftovers.ts";
const { after, before, test } = hostC;
const HERE = dirname(fileURLToPath(import.meta.url)), TMP = tmpDir("au-comms-card-"), BIN = join(TMP, "card");
before(() => execFileSync("cc", ["-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-result", "-Wno-format-truncation", "-D_GNU_SOURCE", "-o", BIN, resolve(HERE, "hud_draw.c"), "-lm"]));
after(() => rmSync(TMP, { recursive: true, force: true }));
// hud_draw.c checks the parsing, the numbers and the widths itself, and ends with the number of the check that failed
for (const how of ["", "idle", "weak", "need", "used", "calm", "mini", "mini2"]) test(`the card: ${how || "all readings"}`, () => {
  const out = join(TMP, "card.ppm");
  execFileSync(BIN, [resolve(HERE, "../assets"), out, ...(how ? [how] : [])]);
  assert.equal(statSync(out).size, 500 * 571 * 3 + 15);
});
