#!/usr/bin/env node
// PostToolUse(Edit|Write): formats the edited C++ file with clang-format 18, the version CI uses.
// Other versions format differently, so without version 18 this does nothing; `make lint` still checks.
import { readFileSync } from "node:fs";
import { spawnSync } from "node:child_process";

let file = "";
try {
  file = JSON.parse(readFileSync(0, "utf8"))?.tool_input?.file_path ?? "";
} catch {
  process.exit(0);
}
if (!/\.(cpp|hpp)$/.test(file)) process.exit(0);

const candidates = [
  "clang-format-18",
  "clang-format",
  "/opt/homebrew/opt/llvm@18/bin/clang-format",
  "/usr/local/opt/llvm@18/bin/clang-format",
];
const bin = candidates.find((c) =>
  /version 18\./.test(spawnSync(c, ["--version"], { encoding: "utf8" }).stdout ?? ""),
);
if (bin) spawnSync(bin, ["-i", file]);
