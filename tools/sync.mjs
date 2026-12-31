// SPDX-License-Identifier: AGPL-3.0-or-later
// f4/ is a copy of the protocol code in free04's device/sdk: both ends must speak the same.
//   node tools/sync.mjs [--check] [free04 checkout, default ../free04]
import { copyFileSync, existsSync, readFileSync, readdirSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
const root = join(dirname(fileURLToPath(import.meta.url)), ".."), args = process.argv.slice(2), check = args.includes("--check");
const from = join(resolve(args.find((a) => !a.startsWith("--")) ?? join(root, "..", "free04")), "device", "sdk");
if (!existsSync(join(from, "f4proto.h"))) { console.error(`no free04 checkout: ${from}`); process.exit(2); }
const text = (p) => readFileSync(p, "utf8").replaceAll("\r\n", "\n");
let differ = 0;
for (const f of readdirSync(join(root, "f4"))) {
  if (text(join(from, f)) === text(join(root, "f4", f))) continue;
  differ++;
  if (!check) copyFileSync(join(from, f), join(root, "f4", f));
  console.log(`${check ? "differs" : "updated"}: f4/${f}`);
}
if (!differ) console.log("f4/ is the same as in free04");
process.exit(check && differ ? 1 : 0);
