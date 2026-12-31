// tests/test_badge_days_math.c —— 倒数日日期换算的已知值校验(host 门禁)。
#include "badge_days_math.h"

#include <stdio.h>

static int failures;

static void expect_eq(int64_t actual, int64_t expected, const char *what)
{
    if (actual != expected) {
        printf("FAIL %s: got %lld, expected %lld\n", what, (long long)actual,
               (long long)expected);
        failures++;
    }
}

int main(void)
{
    // Unix 纪元锚点。
    expect_eq(badge_days_from_civil(1970, 1, 1), 0, "epoch");

    // 与 time()/86400 轴一致的抽查值(2026-01-01 = 20454,递推可核)。
    expect_eq(badge_days_from_civil(2026, 1, 1), 20454, "2026-01-01");
    expect_eq(badge_days_from_civil(2026, 10, 28), 20754, "2026-10-28");

    // 闰日存在:2024-02-28 → 2024-03-01 隔 2 天。
    expect_eq(badge_days_from_civil(2024, 3, 1) - badge_days_from_civil(2024, 2, 28), 2,
              "leap day");
    // 平年:2023-02-28 → 2023-03-01 只隔 1 天。
    expect_eq(badge_days_from_civil(2023, 3, 1) - badge_days_from_civil(2023, 2, 28), 1,
              "non-leap day");

    // 跨年差:2026-10-28 → 2027-01-01 为 65 天(3+30+31+1)。
    expect_eq(badge_days_from_civil(2027, 1, 1) - badge_days_from_civil(2026, 10, 28), 65,
              "cross year");

    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("badge_days_math: PASS\n");
    return 0;
}
