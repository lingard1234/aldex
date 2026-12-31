---
name: review-retry
description: CodeRabbit이 사용량 제한, 크레딧 부족, 무응답으로 PR을 리뷰하지 않았을 때. 제한이 풀리는 시각에 리뷰를 다시 요청하고 이어서 처리한다.
---

# 제한이 풀리면 다시 리뷰 요청하기

리뷰 없이 병합하지 않는다. 결제, 요금제 변경, 추가 사용 허용은 하지 않는다. 필요하면 경수 님에게 알린다.

## 1. 지금 상태 보기

제한에 걸려도 체크는 실패가 아니라 중립이나 성공으로 나온다. 체크의 색이 아니라 제목과 댓글을 본다.

```bash
R=repos/lingard1234/aldex; PR=<번호>
SHA=$(gh api $R/pulls/$PR --jq .head.sha)
gh api $R/commits/$SHA/check-runs --jq '.check_runs[] | select(.name=="CodeRabbit") | [.started_at, .status, .conclusion, .output.title] | @tsv'
gh api --paginate "$R/issues/$PR/comments?per_page=100" --jq '.[] | select(.user.login=="coderabbitai[bot]") | [.updated_at, .body] | @tsv'
# 누가 언제 리뷰를 요청했는지. "reviews remaining?"은 요청이 아니라서 빠진다
gh api --paginate "$R/issues/$PR/comments?per_page=100" --jq '.[] | select(.user.login!="coderabbitai[bot]") | select(.body | test("^\\s*@coderabbitai (full )?review\\b")) | [.created_at, .user.login] | @tsv'
```

**이번 요청의 응답만 본다.** 이번 요청은 마지막 `@coderabbitai review` 댓글이고, 없으면 PR을 리뷰 준비로 바꾼 때다. 그보다 먼저 시작한 체크(`started_at`)와 그 뒤로 바뀌지 않은 댓글(`updated_at`)은 이전 리뷰나 이전 제한의 것이니 빼고 판단한다.

| 체크 제목이나 댓글 | 뜻 | 할 일 |
| --- | --- | --- |
| `Finished` | 이 커밋을 리뷰함 | 끝. 지적을 처리한다 |
| 진행 중 | 리뷰하는 중 | 기다린다. 다시 요청하지 않는다 |
| `Review skipped: incremental reviews are disabled` | 요청하지 않아서 안 함 | 다시 리뷰받아야 하는 변경이면 `@coderabbitai review`를 남긴다. 남은 횟수가 0이면 먼저 2번 |
| `Review rate limited` 또는 댓글에 rate limit | 시간당 횟수 제한 | 2번 |
| 댓글에 크레딧이 없다거나 결제 때문에 리뷰를 멈췄다는 안내 | 월 크레딧 부족 | 2번 |
| 이번 요청의 응답이 하나도 없음 | 30분이 안 지났으면 기다린다. 지났으면 무응답. CodeRabbit이 알림을 놓쳤을 수 있다 | 2번의 4 |
| 그 밖의 이유 | 제한이 아님 | 원인을 고친다. 모르면 알린다 |

## 2. 풀리는 시각 정하기

처음 맞는 것을 쓰고, 5분을 더한다. 시각은 모두 UTC로 바꾼다.

1. 댓글에 적힌 시각이나 남은 시간("Next included review available in 50 minutes"). 남은 시간은 지금이 아니라 그 댓글의 `updated_at`에 더한다.
2. 크레딧 부족이면 댓글의 "Your balance resets to ... on ..."에 나온 날짜. 이 PR에 없으면 최근 PR의 댓글에서 찾는다.
3. PR에 `@coderabbitai reviews remaining?`을 한 번 남겨 받은 답. 이 질문은 리뷰를 쓰지 않는다.
4. 횟수 제한인데 시각을 모르거나 무응답이면 1시간 뒤. 횟수는 정각에 초기화되지 않고 먼저 쓴 것부터 한 시간이 지나면 하나씩 돌아온다.

공개 저장소는 무료지만 시간당 리뷰 횟수가 적다(#39에서는 1번). 리뷰 본문 끝의 "Included review availability"에 남은 횟수가 0이면, 마지막 리뷰에서 1시간이 지난 뒤에 요청한다.

크레딧 부족인데 날짜를 모르면 추측하지 말고 알린다.

### 순서 정하기

리뷰 횟수는 저장소의 PR들이 함께 쓴다. 동시에 요청하면 하나만 리뷰되고 나머지는 요청 횟수만 쓴다. 그래서 "리뷰 대기" 줄을 예약표로 쓴다. 리뷰 준비로 바꾸는 것도 리뷰를 한 번 쓰므로 똑같이 한다.

```bash
# 열린 PR의 예약 시각
gh api "$R/pulls?state=open&per_page=100" --jq '.[] | select(.user.login=="lingard1234") | [.number, .draft, ((.body // "") | [scan("리뷰 대기: [^\\n]*")] | first)] | @tsv'
# 최근 PR 10개의 마지막 리뷰 시각. 닫힌 PR의 리뷰도 횟수에 들어간다
for n in $(gh api "$R/pulls?state=all&sort=updated&direction=desc&per_page=10" --jq '.[].number'); do
  gh api --paginate "$R/pulls/$n/reviews?per_page=100" --jq ".[] | select(.user.login==\"coderabbitai[bot]\") | [$n, .submitted_at] | @tsv" | tail -1
done
```

1. 내 시각은 위에서 정한 시각, 가장 늦은 리뷰의 65분 뒤, 다른 PR이 예약한 가장 늦은 시각의 65분 뒤 중 가장 늦은 것이다. 이미 지난 시각이면 지금이다.
2. 지금 바로 요청할 때도 본문에 "리뷰 대기" 줄을 먼저 적고, 1분 뒤 예약을 다시 읽는다. 다른 PR의 시각과 65분 안으로 겹치면 번호가 큰 PR이 1항으로 시각을 다시 정한다.
3. 요청하기 직전에도 다시 읽는다. 내 시각 전에 다른 PR이 리뷰를 받아 65분이 안 지났으면 요청하지 않고 시각만 고친다. "요청" 횟수는 올리지 않는다.

draft PR은 그 시각에 리뷰 준비로 바꾸면 된다. 자동으로 리뷰하므로 `@coderabbitai review`를 따로 남기지 않는다.

## 3. 기다리기

1. PR 본문 맨 위에 한 줄을 적는다. 이미 있으면 고친다. 다음 실행은 이 줄만 보고 이어서 한다.

   `리뷰 대기: 2027-01-29 18:31 UTC 이후 다시 요청 (크레딧 부족, 요청 0번)`

2. 24시간 넘게 기다려야 하면 언제 풀리는지와 그동안 자동 개발이 멈춘다는 것을 경수 님에게 한 번만 알린다.
3. 그 시각에 이 스킬을 다시 하도록 이 세션에 알림을 예약하고(`send_later`) 턴을 끝낸다. 잠들거나 반복 조회하며 기다리지 않는다. 예약 도구가 없으면 적어 둔 줄로 충분하다. 다음 실행이 이어서 한다.

## 4. 다시 요청하기

1. 본문에 "리뷰 중단"이 있으면 1번으로 상태만 본다. 그 뒤 리뷰가 왔으면 5항으로 가고, 아니면 요청하지 않고 끝낸다. "리뷰 대기"의 시각이 안 지났어도 아무것도 하지 않고 끝낸다.
2. 1번을 다시 한다. PR이 닫혔거나, 이미 리뷰했거나, 리뷰하는 중이거나, 적힌 시각 뒤에 누가 이미 요청했고 아직 30분이 안 지났거나, 본문의 "요청"이 5번이면 새로 요청하지 않는다.
3. 2번의 "순서 정하기" 3항을 한 뒤 `@coderabbitai review`를 한 번 남기고(draft면 리뷰 준비로 바꾸고), 본문의 "요청" 횟수를 하나 올린다.
4. 10분쯤 뒤 1번으로 확인한다. 아직 응답이 없으면 요청한 지 30분이 되는 때에 한 번 더 확인하도록 예약한다. 또 제한이거나 무응답이면 2번으로 새 시각을 정하고, 본문의 줄을 그 시각으로 고친 뒤 3번처럼 기다린다. 시각을 모르는 채 1시간씩 기다리는 것은 2시간, 4시간으로 늘린다. 다섯 번 요청해도 안 되면 본문의 줄을 `리뷰 중단: 요청 5번 실패, 확인 필요`로 바꾸고 한 번 알린 뒤 멈춘다.
5. 리뷰가 오면 본문의 "리뷰 대기"나 "리뷰 중단" 줄을 지우고, 지적 처리와 병합을 이어서 한다. `/next-feature`가 만든 PR이면 그 스킬의 5번과 6번이다. 다른 PR은 지적까지만 처리하고 병합하지 않는다.
