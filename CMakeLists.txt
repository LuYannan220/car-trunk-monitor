#===============================================================================
# @brief    cmake file
# 新建：汽车后备箱储物环境监测 示例（AHT20 温湿度 + SSD1306 OLED + 按键开/闭箱 + 华为云上报）
#===============================================================================
# 修改说明：原来这里用了两条 set(... PARENT_SCOPE)，第二条只带新文件，
# 会把第一条的结果覆盖掉（导致 car_trunk.c / aht20.c / ssd1306.c 不进编译）。
# 现改为先在本目录凑齐列表，最后一次性传给上层。
set(CAR_TRUNK_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/aht20.c
    ${CMAKE_CURRENT_SOURCE_DIR}/car_trunk.c
    ${CMAKE_CURRENT_SOURCE_DIR}/ssd1306_fonts.c
    ${CMAKE_CURRENT_SOURCE_DIR}/ssd1306.c
    ${CMAKE_CURRENT_SOURCE_DIR}/wifi_connect.c
    ${CMAKE_CURRENT_SOURCE_DIR}/cjson_demo.c
    ${CMAKE_CURRENT_SOURCE_DIR}/car_trunk_cloud.c
    ${CMAKE_CURRENT_SOURCE_DIR}/car_trunk_ap.c
)

set(SOURCES "${SOURCES}" ${CAR_TRUNK_SOURCES} PARENT_SCOPE)
set(PUBLIC_HEADER "${PUBLIC_HEADER}" "${CMAKE_CURRENT_SOURCE_DIR}" PARENT_SCOPE)
