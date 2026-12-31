// main/badge_avatar.h —— 自定义头像/LOGO:storage 分区存储 + LVGL 图像描述符。
//
// 手机面板上传的图片以 RGB565A8 裸像素(RGB565 平面 + A8 alpha 平面,共 w*h*3 字节)
// 写入 storage 分区固定位槽,头部 8 字节 magic+w+h 最后写入作为提交标记:
// 上传中途断电/断连时头部缺失,启动检查即判无效,天然防半截数据。
// 渲染用 esp_partition_mmap 零拷贝,LVGL9 原生支持 RGB565A8 混合。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "lvgl.h"

#define BADGE_CUSTOM_IMG_W 110
#define BADGE_CUSTOM_IMG_H 110
// RGB565 平面(2B/px) + A8 平面(1B/px)
#define BADGE_CUSTOM_IMG_BYTES (BADGE_CUSTOM_IMG_W * BADGE_CUSTOM_IMG_H * 3)
#define BADGE_LOGO_IMG_W 48
#define BADGE_LOGO_IMG_H 48
#define BADGE_LOGO_IMG_BYTES (BADGE_LOGO_IMG_W * BADGE_LOGO_IMG_H * 3)

typedef enum {
    BADGE_AVATAR_KIND_IMG = 0,   // 头像位(110x110)
    BADGE_AVATAR_KIND_LOGO = 1,  // 公司 LOGO 位(48x48)
} badge_avatar_kind_t;

// 启动时校验两个位槽并把有效者 mmap 进地址空间。可重复调用。
esp_err_t badge_avatar_init(void);

// 该位槽是否有一张有效的上传图(决定形象循环是否包含"自定义"档)。
bool badge_avatar_valid(badge_avatar_kind_t kind);

// 有效上传图的 LVGL 描述符(RGB565A8,直接指向 mmap 区域);无效返回 NULL。
const lv_image_dsc_t *badge_avatar_image(badge_avatar_kind_t kind);

// ---- 上传三段式(badge_web 的 POST handler 调用;httpd 任务上下文) ----
// begin:置无效并让 UI 立即回退渲染,擦除位槽;返回后 chunk 只能写本 kind。
// chunk:流式追加像素;内部维护偏移,调用方须按序传全部字节。
// commit:写头部提交标记,重新 mmap,通知 UI 重绘。
// abort:上传中断(连接断开/尺寸不符)时放弃本次,允许之后重新 begin。
esp_err_t badge_avatar_upload_begin(badge_avatar_kind_t kind);
esp_err_t badge_avatar_upload_chunk(badge_avatar_kind_t kind, const uint8_t *data, size_t len);
esp_err_t badge_avatar_upload_commit(badge_avatar_kind_t kind);
void badge_avatar_upload_abort(badge_avatar_kind_t kind);
