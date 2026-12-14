# STM32 safety controller

The firmware is board-agnostic, using only HAL calls. It works on any STM32 F or G series part, such as a Nucleo-F446RE or Nucleo-G431RB.

## NUCLEO-G474RE: no CubeIDE needed

`nucleo_g474/` is a register-level port: it supplies the few HAL calls `app.c` uses, plus the startup code and linker script. Any `arm-none-eabi-gcc` builds it.

```sh
cd stm32/nucleo_g474
make flash                      # build, then copy the .bin to the ST-LINK drive
make clean; make LINK_VCP=1 flash && python3 hil_test.py /dev/cu.usbmodem*   # test from a PC, no Pi
```

Pins: link USART1 TX = PA9 (D8), RX = PA10 (D2). LD2 (PA5) lights in SAFE. Green LED = PA6 (D12), yellow = PA7 (D11), SAFE_OUT = PB0 (A3), button = B1. Every frame the STM32 sends is also copied to the ST-LINK USB serial, so a PC can watch the state while the Pi drives it.

## CubeMX / STM32CubeIDE setup (other boards)

1. Create a new STM32 project for your board.
2. Configure one **USART** for the Pi link: asynchronous, 115200 8N1, with the **global interrupt enabled**. Use a USART that's on the header pins, not the ST-Link VCP. On most Nucleo-64 boards USART1 (PA9 TX / PA10 RX) works.
3. Configure the GPIOs:
   - outputs with the user labels `LED_G`, `LED_Y`, `LED_R`, `SAFE_OUT`
   - an input labelled `BTN`, which can be the board's user button (B1, usually PC13, active-low)
   - If your button is active-high, add `BTN_ACTIVE_LOW=0` to the preprocessor defines.
4. Optional: enable **IWDG** with a timeout of about 500 ms. `app.c` refreshes it automatically.
5. Generate the code. Then add `stm32/app/app.c` and `common/frame.c` to the project sources, and add `stm32/app` and `common` to the include paths.
6. In `main.c`, add the two calls:
   ```c
   /* USER CODE BEGIN Includes */
   #include "app.h"
   /* USER CODE BEGIN 2 */
   app_init(&huart1);          /* the USART you chose for the Pi link */
   /* USER CODE BEGIN 3 */  (inside while (1))
   app_loop();
   ```
   `app.c` defines `HAL_UART_RxCpltCallback` and `HAL_UART_ErrorCallback`. Don't define them again in `main.c`.

## Behaviour

| state | LEDs | SAFE_OUT | entered when |
|---|---|---|---|
| WAIT | yellow blinking | low | power-up, before the first heartbeat |
| NORMAL | green (yellow while the guardian is shedding) | low | a valid heartbeat arrives |
| SAFE | red | **high** | no heartbeat for 200 ms, or reported risk ≥ 95% for 1 s |

To leave SAFE, the STM32 needs 10 consecutive good heartbeats. Pressing the button sends `BTN`, and the guardian then cycles baseline → fixed → smart.

## Host test

`test/` runs the state machine on a PC against fake HAL functions:

```sh
cd stm32/test && cc -I. -I../app -I../../common test_app.c ../app/app.c ../../common/frame.c -o test_app && ./test_app
```
