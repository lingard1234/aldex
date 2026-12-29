#!/usr/bin/env bash
# Month-to-date cost by service (Cost Explorer API calls themselves cost a little; run it by hand, not in a loop)
set -euo pipefail
START=$(date -u +%Y-%m-01); END=$(date -u -d tomorrow +%Y-%m-%d 2>/dev/null || date -u -v+1d +%Y-%m-%d)
aws ce get-cost-and-usage --time-period Start="$START",End="$END" --granularity MONTHLY \
  --metrics UnblendedCost --group-by Type=DIMENSION,Key=SERVICE \
  --query 'ResultsByTime[0].Groups[?Metrics.UnblendedCost.Amount>`0.001`].[Keys[0],Metrics.UnblendedCost.Amount]' --output table
