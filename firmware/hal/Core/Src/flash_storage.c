#include "flash_storage.h"
#include "main.h"
#include <string.h>

/* STM32F103C8 的第 60、61 页存设置，第 62、63 页存历史。每页 1 KB。
 * 起点由链接脚本提供，避免程序代码和数据区共用同一页。
 *
 * 每次追加一份完整数据，布局为 [序号 4][数据 N][CRC16 2][完成标志 2]。
 * 一页可存 64 份设置或 11 份历史。写满才换页，换页只擦另一页。
 * 完成标志最后写。写到一半断电时，原有的完整数据仍可用于恢复。 */
_Static_assert(FLASH_PAGE_SIZE == 1024U, "Storage requires 1 KB pages");
extern uint8_t __flash_storage_start__[4U * FLASH_PAGE_SIZE];

typedef struct {
    uint8_t count[2];                          // 两类记录各自的有效条数
    HistoryRecord item[2][FLASH_RECORD_LIMIT]; // 第一个下标是 RecordType
} History;

// 直接保存结构体的字节。以后调整结构体布局时，要同时更换对应的完成标志。
_Static_assert(sizeof(Settings) == 8 && sizeof(History) == 82, "Check Flash data format");
enum { EXTRA = 8, SETTINGS_MARK = 0xA501, HISTORY_MARK = 0xB401 };

typedef struct {
    uint8_t *base;       // 这一对页的起始地址
    uint16_t size;       // 单份数据的长度，不含序号、CRC 和完成标志
    uint16_t mark;       // 完成标志，同时区分数据类型和版本
    uint8_t *latest;     // 最近一次有效写入的位置，首次使用时为 NULL
    uint32_t sequence;   // 每保存一次加 1，与 RTC 校时无关
} PagePair;

static PagePair config_pages = {
    .base = __flash_storage_start__, .size = sizeof(Settings), .mark = SETTINGS_MARK
};
static PagePair history_pages = {
    .base = __flash_storage_start__ + 2U * FLASH_PAGE_SIZE,
    .size = sizeof(History), .mark = HISTORY_MARK
};

static const Settings defaults = {35, 45, 80, 30};
static Settings current;
static History history;
static bool ready;

// CRC-16/CCITT-FALSE 校验序号和数据，启动时忽略校验失败的内容。
static uint16_t crc16(const uint8_t *data, unsigned len)
{
    uint16_t crc = 0xFFFF;
    for (unsigned i = 0; i < len; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc & 0x8000U) ? (crc << 1) ^ 0x1021 : (crc << 1);
    }
    return crc;
}

// 两页都要检查。即使中间有一次写入被断电打断，后面也可能有完整数据。
static void restore(PagePair *pair, void *out)
{
    unsigned len = pair->size + EXTRA;
    pair->latest = NULL;
    pair->sequence = 0;

    for (unsigned page = 0; page < 2; ++page) {
        uint8_t *base = pair->base + page * FLASH_PAGE_SIZE;
        for (unsigned offset = 0; offset + len <= FLASH_PAGE_SIZE; offset += len) {
            uint8_t *p = base + offset;
            uint16_t mark, crc;
            uint32_t seq;
            // 历史每份 90 字节，序号不一定按 4 字节对齐，用 memcpy 读取。
            memcpy(&mark, p + len - 2, 2);
            if (mark != pair->mark) continue;
            memcpy(&crc, p + len - 4, 2);
            if (crc != crc16(p, len - 4)) continue;
            // 历史的前两字节是条数，先限定范围，防止异常数据使数组下标越界。
            if (pair == &history_pages && (p[4] > FLASH_RECORD_LIMIT || p[5] > FLASH_RECORD_LIMIT))
                continue;

            memcpy(&seq, p, 4);
            // 用无符号差值比较新旧，序号从 0xFFFFFFFF 回到 0 后仍可判断。
            if (!pair->latest || seq - pair->sequence < 0x80000000U) {
                pair->latest = p;
                pair->sequence = seq;
            }
        }
    }
    if (pair->latest) memcpy(out, pair->latest + 4, pair->size);
}

static bool is_blank(const uint8_t *p, unsigned len)
{
    for (unsigned i = 0; i < len; ++i)
        if (p[i] != 0xFF) return false;
    return true;
}

// 解锁后调用。跳过断电留下的半条数据，绝不在已编程的半字上重复写入。
static uint8_t *next_slot(const PagePair *pair)
{
    unsigned len = pair->size + EXTRA;
    uint8_t *a = pair->base;
    uint8_t *b = a + FLASH_PAGE_SIZE;
    uint8_t *page = (pair->latest && pair->latest >= b) ? b : a;

    for (unsigned offset = 0; offset + len <= FLASH_PAGE_SIZE; offset += len)
        if (is_blank(page + offset, len)) return page + offset;

    // 当前页已满。保留它作为备份，新数据从另一页的开头写起。
    page = (page == a) ? b : a;
    if (!is_blank(page, FLASH_PAGE_SIZE)) {
        FLASH_EraseInitTypeDef erase = {0};
        uint32_t page_error;
        erase.TypeErase = FLASH_TYPEERASE_PAGES;
        erase.PageAddress = (uintptr_t)page;
        erase.NbPages = 1;
        if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK) return NULL;
        if (!is_blank(page, FLASH_PAGE_SIZE)) return NULL;
    }
    return page;
}

// STM32F1 按半字（2 字节）编程。每写完一个半字立即读回检查，失败就停止。
static bool program(uint8_t *dst, const uint8_t *src, unsigned len)
{
    for (unsigned i = 0; i < len; i += 2) {
        uint16_t word;
        memcpy(&word, src + i, 2);
        if (word == 0xFFFF) continue;  // 目标已擦除，无需写入全 1
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, (uintptr_t)(dst + i), word) != HAL_OK)
            return false;
        if (*(volatile const uint16_t *)(dst + i) != word) return false;
    }
    return true;
}

static bool save(PagePair *pair, const void *data)
{
    uint8_t buf[sizeof(History) + EXTRA];
    unsigned len = pair->size + EXTRA;
    uint32_t seq = pair->sequence + 1U;
    memcpy(buf, &seq, 4);
    memcpy(buf + 4, data, pair->size);
    uint16_t crc = crc16(buf, len - 4);
    memcpy(buf + len - 4, &crc, 2);
    memcpy(buf + len - 2, &pair->mark, 2);  // 位于末尾，确保前面全部成功才会写入

    if (HAL_FLASH_Unlock() != HAL_OK) return false;
    uint8_t *slot = next_slot(pair);
    bool ok = slot && program(slot, buf, len);
    HAL_FLASH_Lock();
    if (!ok) return false;

    pair->latest = slot;
    pair->sequence = seq;
    return true;
}

/* 以下是主循环调用的接口。读操作直接使用 RAM 中的副本，不反复扫描 Flash。 */
void Flash_Init(void)
{
    current = defaults;
    memset(&history, 0, sizeof history);
    restore(&config_pages, &current);
    restore(&history_pages, &history);
    ready = true;
}

bool Flash_LoadSettings(Settings *out)
{
    if (!out) return false;
    *out = ready ? current : defaults;

    // 兼容旧版保存的窄湿度区间。优先保留下限，靠近 100% 时使用 95%～100%。
    // 仅调整本次读取的副本，用户确认保存时才写入 Flash。
    if (out->hum_high < out->hum_low + HUM_MIN_GAP) {
        if (out->hum_low > 100 - HUM_MIN_GAP) out->hum_low = 100 - HUM_MIN_GAP;
        out->hum_high = out->hum_low + HUM_MIN_GAP;
    }
    return ready && config_pages.latest != NULL;
}

bool Flash_SaveSettings(const Settings *s)
{
    if (!ready || !s) return false;
    if (s->temp_warning >= s->temp_alarm || s->temp_alarm > 150 ||
        s->hum_low + HUM_MIN_GAP > s->hum_high || s->hum_high > 100) return false;

    if (config_pages.latest && memcmp(&current, s, sizeof current) == 0) return true;
    if (!save(&config_pages, s)) return false;
    current = *s;
    return true;
}

static bool valid_type(RecordType type)
{
    return type == RECORD_TEMP || type == RECORD_COLLISION;
}

static bool valid_time(const HistoryRecord *r)
{
    static const uint8_t days[] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (r->year > 99 || r->month < 1 || r->month > 12) return false;
    unsigned max_day = days[r->month];
    if (r->month == 2 && r->year % 4 == 0) ++max_day;  // 仅支持 2000~2099 年
    return r->day >= 1 && r->day <= max_day &&
           r->hour < 24 && r->minute < 60 && r->second < 60;
}

bool Flash_SaveRecord(const HistoryRecord *r)
{
    if (!ready || !r || !valid_type(r->type) || r->time_valid > 1) return false;
    if (r->time_valid && !valid_time(r)) return false;

    // 先在临时副本中插入记录，写入成功再替换 RAM 数据，失败不会挤掉旧记录。
    History next = history;
    unsigned type = r->type;
    if (next.count[type] < FLASH_RECORD_LIMIT) ++next.count[type];
    for (unsigned i = next.count[type] - 1; i > 0; --i)
        next.item[type][i] = next.item[type][i - 1];

    HistoryRecord *first = &next.item[type][0];
    *first = *r;
    if (!r->time_valid) {
        first->year = first->month = first->day = 0;
        first->hour = first->minute = first->second = 0;
    }
    if (!save(&history_pages, &next)) return false;
    history = next;
    return true;
}

uint8_t Flash_GetRecordCount(RecordType type)
{
    return ready && valid_type(type) ? history.count[type] : 0;
}

bool Flash_ReadRecord(RecordType type, uint8_t index, HistoryRecord *out)
{
    if (!out || index >= Flash_GetRecordCount(type)) return false;
    *out = history.item[type][index];
    return true;
}

bool Flash_ClearRecord(RecordType type)
{
    if (!ready || !valid_type(type)) return false;
    if (!history.count[type]) return true;

    // 保存“该类为空”的新版本。另一类记录原样保留，旧版本等换页时再擦除。
    History next = history;
    next.count[type] = 0;
    memset(next.item[type], 0, sizeof next.item[type]);
    if (!save(&history_pages, &next)) return false;
    history = next;
    return true;
}
