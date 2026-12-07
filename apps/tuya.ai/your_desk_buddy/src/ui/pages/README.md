# 页面目录约定

当前默认首页为 `ui_home.c/.h`，双GIF播放完成后进入，布局和接口见 `../../docs/HOME.md`。
设置页为 `ui_settings.c/.h`，Home点击/编码器短按进入，Back返回；见 `../../docs/SETTINGS.md`。
子页为 `ui_takephoto.c/.h` 与共用的 `ui_level_page.c/.h`，详情见 `../../docs/SETTING_SUBPAGES.md`。
网络解绑预览使用 `ui_network.c/.h`，OTA 的五种状态由 `ui_ota_page.c/.h` 管理，详见 `../../docs/NET_OTA.md`。
后续产品页面也放在这里，建议每页一组 `ui_<页面名>.c/.h`，
例如 `ui_settings.c/.h`。明确页面父对象和由谁销毁对象。
LVGL 定时器、事件回调和动态内存必须随页面退出释放；异步业务回调不得持有已销毁控件。
源文件显式加入 `../CMakeLists.txt`。

`../ui_app.c` 的 `ui_show_main()` 选择动画后的目标页面，当前调用 `ui_home_show()`。
页面不直接配置 GPIO、SPI 或背光，通过 `../services/` 获取业务数据和发出操作。
每次增加页面，在 `../../docs/UI_MIGRATION.md` 更新功能记录和依赖，再刷新迁移清单。
