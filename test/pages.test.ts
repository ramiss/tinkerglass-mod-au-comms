// The mod's own pages (list of mods, camera gyro, small card), driven with buttons and drawn on this PC: ui.sh.
// Runs from a tinkerglass checkout (mods-external/<this mod>).
import { execFileSync } from "node:child_process";
import { rmSync } from "node:fs";
import assert from "node:assert/strict";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { linuxC } from "../../../host/testing.ts";
import { tmpDir } from "../../../host/leftovers.ts";
const { after, test } = linuxC;
const HERE = dirname(fileURLToPath(import.meta.url)), TMP = tmpDir("au-comms-pages-");
after(() => rmSync(TMP, { recursive: true, force: true }));
test("the pages: order and switches, live gyro, saving, Race Mode, placing the card", () => {
  const out = execFileSync("bash", [resolve(HERE, "ui.sh"), resolve(HERE, "../../.."), TMP], { encoding: "utf8" });
  assert.equal(out.match(/^ok /gm)?.length, 5, out);
});
