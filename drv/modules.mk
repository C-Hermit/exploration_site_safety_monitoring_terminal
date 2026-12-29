# 默认模块清单，同时用于内核构建和上板打包。继电器与电机共用 GPIOC30，不同时启用。
MODULES := drv/adc/adc_driver.ko drv/beep/beep_driver.ko drv/dc_motor/dc_motor_driver.ko \
           drv/led/fs6818_led.ko drv/zlg72128/key-zlg72128.ko
