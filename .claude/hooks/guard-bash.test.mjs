// node --test .claude/hooks/*.test.mjs
import { test } from "node:test";
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";

const hook = fileURLToPath(new URL("./guard-bash.mjs", import.meta.url));
const run = (command) =>
  spawnSync("node", [hook], { input: JSON.stringify({ tool_input: { command } }) }).status;

const blocked = [
  'git commit -m "feat: x\n\nCo-Authored-By: Claude <noreply@anthropic.com>"',
  "git commit -F - <<'EOF'\nfeat: x\n\nClaude-Session: https://claude.ai/code/s\nEOF",
  'gh api repos/o/r/pulls -f body="Generated with [Claude Code](https://claude.com/claude-code)"',
  "git push --force origin feat/#1-x",
  "git push -f",
  "git push --force-with-lease",
  "git push origin dev",
  "git push origin HEAD:main",
  "git -C /tmp/aldex push origin main",
  "git add -A",
  "git add .",
  "cd ctc && git add --all && git status",
  "git commit --no-verify -m 'fix: x'",
  "git reset --hard origin/dev",
  "git clean -fd",
];
const allowed = [
  "make test",
  "git add module/pmc/src/PMStateMachine.cpp .gitignore",
  "git add ./CLAUDE.md",
  'git commit -m "docs: --force와 git add . 금지 규칙 추가"',
  "git push -u origin feat/#1-dev-tools",
  "git fetch origin dev",
  "git log origin/dev..HEAD",
  "grep -rn 'Co-Authored-By: Claude' .",
  "git reset HEAD~1",
];

for (const c of blocked) test(`blocks: ${c.split("\n")[0]}`, () => assert.equal(run(c), 2));
for (const c of allowed) test(`allows: ${c}`, () => assert.equal(run(c), 0));
test("ignores input that is not JSON", () =>
  assert.equal(spawnSync("node", [hook], { input: "x" }).status, 0));
