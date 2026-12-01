# 所有插件都是 MODULE 库：只被 LoadLibrary 加载，不需要导出符号表。
# 输出统一放到 bin/plugins/，主程序启动时扫这个目录。
add_subdirectory(voltage)
add_subdirectory(current)
add_subdirectory(comm)