#!/usr/bin/env node
// PreToolUse(Bash): blocks commands that break the repository rules in CLAUDE.md.
// Exit 2 blocks the call and shows stderr to Claude. This is a seat belt, not a sandbox:
// it reads the command text, so a rule can be worded around.
import { readFileSync } from "node:fs";

let cmd = "";
try {
  cmd = JSON.parse(readFileSync(0, "utf8"))?.tool_input?.command ?? "";
} catch {
  process.exit(0);
}

const attribution =
  /co-authored-by:.*(claude|anthropic)|claude-session:|generated (with|by) \[?claude|noreply@anthropic\.com|claude\.ai\/code/i;
// Quoted text is dropped for the option checks, so a commit message may mention "--force".
const bare = cmd.replace(/<<-?\s*(['"]?)(\w+)\1[\s\S]*?\n\s*\2\b/g, " ").replace(/'[^']*'|"[^"]*"/g, '""');
const git = (rest) => new RegExp(`\\bgit\\b(?:\\s+-[cC]\\s+\\S+)*\\s+${rest}`);

const rules = [
  [
    /\bgit\b[\s\S]*\bcommit\b|\bgh\s/.test(bare) && attribution.test(cmd),
    "커밋, PR, 이슈, 댓글에 Claude 표시를 넣지 않는다. 그 줄을 빼고 다시 실행한다.",
  ],
  [git("push\\b[^;&|]*\\s(--force\\S*|-f)(\\s|$)").test(bare), "force push는 하지 않는다."],
  [
    git("push\\b[^;&|]*\\s(\\S+:)?(refs/heads/)?(main|dev)(\\s|$)").test(bare),
    "main과 dev에는 직접 push하지 않는다. 브랜치를 올리고 PR을 만든다.",
  ],
  [
    git("add\\b[^;&|]*\\s(-A|--all|\\.)(\\s|$)").test(bare),
    "git add -A / git add . 대신 파일을 이름으로 스테이징한다.",
  ],
  [git("[^;&|]*\\s--no-verify\\b").test(bare), "--no-verify로 검사를 건너뛰지 않는다."],
  [
    git("(reset\\b[^;&|]*\\s--hard|clean\\b[^;&|]*\\s-\\w*f)").test(bare),
    "커밋하지 않은 작업이 사라지는 명령이다. 경수 님에게 직접 실행해 달라고 한다.",
  ],
];

const hit = rules.find(([matched]) => matched);
if (hit) {
  process.stderr.write(`[aldex] 차단: ${hit[1]}\n`);
  process.exit(2);
}
