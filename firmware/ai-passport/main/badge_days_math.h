// main/badge_days_math.h —— 倒数日日期换算(纯函数,host 门禁可测)。
#pragma once

#include <stdint.h>

// 公历日期 → epoch 天数(proleptic Gregorian,与 Unix 时间戳/86400 同轴;
// Howard Hinnant days_from_civil 算法)。入参须为有效日期。
int64_t badge_days_from_civil(int y, unsigned m, unsigned d);
