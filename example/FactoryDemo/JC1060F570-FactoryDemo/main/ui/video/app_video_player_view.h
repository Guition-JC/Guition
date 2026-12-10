#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*app_video_player_view_toast_cb_t)(const char *message);
/** Poll backend startup on the UI task. Return true when startup has finished. */
typedef bool (*app_video_player_startup_cb_t)(app_video_player_view_toast_cb_t toast);

/**
 * @brief 在指定容器中创建视频播放器页面。
 * @param parent 播放页面的父对象。
 * @param toast_cb 显示提示信息的回调。
 * @param poll_startup 在界面线程查询后台启动是否结束的回调。
 * @return 页面已创建且可刷新时返回 true。
 */
bool app_video_player_view_build(lv_obj_t *parent, app_video_player_view_toast_cb_t toast_cb,
                                 app_video_player_startup_cb_t poll_startup);

/**
 * @brief 停止刷新并释放页面持有的解码缓冲区。
 */
void app_video_player_view_cleanup(void);

#ifdef __cplusplus
}
#endif
