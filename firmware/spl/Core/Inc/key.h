#pragma once

/* 短按在释放后报告，长按在达到阈值时报告一次。按住不重复，松手不补报短按。 */
typedef enum {
    KEY_NONE,
    KEY_SW201_SHORT, KEY_SW202_SHORT, KEY_SW203_SHORT,
    KEY_SW201_LONG,  KEY_SW202_LONG,  KEY_SW203_LONG
} KeyEvent;

#define KEY_DEBOUNCE_MS 20u
#define KEY_LONG_MS     1000u

/* 在 Board_GPIO_Init 后调用。也可在进入报警页时调用，忽略此前已经按住的键。 */
void Key_Init(void);
/* 主循环反复调用，统一处理三个按键的消抖和长短按。多键同时按下时忽略本次操作，直到全部释放。 */
KeyEvent Key_Scan(void);
