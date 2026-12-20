/**
 * @file sim/device.c
 * @brief Dữ liệu thiết bị: nạp/lưu file cấu hình, tạo chuỗi INFO, kiểm tra
 *        và áp các thông số `k=v` của lệnh SET.
 */
#include "sim/device.h"

#include "common/net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int write_sched_into(char *dst, size_t sz, const struct device *d);

/** Tên chữ của từng loại thiết bị, thứ tự phải khớp với enum dtype. */
static const char *TNAME[DT_COUNT] = {
    "SENSOR", "EGG", "FEEDER", "DRINKER", "FAN", "HEATER", "MIST"
};

const char *dtype_name(enum dtype t)
{
    if (t < 0 || t >= DT_COUNT)
        return "?";
    return TNAME[t];
}

enum dtype parse_type(const char *s)
{
    int i;
    for (i = 0; i < DT_COUNT; i++)
        if (strcmp(s, TNAME[i]) == 0)
            return (enum dtype)i;
    return DT_COUNT;
}

/** Sinh id thiết bị ngẫu nhiên gồm 8 ký tự hex. */
static void gen_id(char *out)
{
    char hex[DEVICE_ID_HEX * 2 + 1];
    random_hex(hex, DEVICE_ID_HEX);
    memcpy(out, hex, DEVICE_ID_HEX);
    out[DEVICE_ID_HEX] = '\0';
}

/** Xóa lịch hẹn giờ: mọi mốc = -1 ("không dùng"). */
static void init_sched(struct device *d)
{
    int i;
    for (i = 0; i < MAX_SCHED; i++) {
        d->sched[i] = -1;
        d->fired_day[i] = -1;
    }
}

/**
 * @brief Tạo thiết bị mặc định cho loại `t` (id ngẫu nhiên, mật khẩu 123456,
 *        đang bật, chế độ AUTO) cùng các thông số mặc định của loại đó.
 */
static void default_dev(struct device *d, enum dtype t)
{
    memset(d, 0, sizeof *d);
    gen_id(d->id);
    d->type = t;
    strcpy(d->pass, "123456");
    d->power = 1;
    d->mode = 1;
    d->running = 0;
    d->temp = 25.0;
    d->hum = 60.0;
    d->total = 0;
    d->eggs = 0;
    init_sched(d);
    switch (t) {
    case DT_FEEDER:
        d->w = 0.5;
        d->sched[0] = 6 * 60;
        d->sched[1] = 17 * 60;
        d->nsched = 2;
        break;
    case DT_DRINKER:
        d->vw = 1.0;
        d->sched[0] = 6 * 60;
        d->sched[1] = 12 * 60;
        d->sched[2] = 17 * 60;
        d->nsched = 3;
        break;
    case DT_FAN:
        d->tmax = 30.0;
        d->tp1 = 26.0;
        break;
    case DT_HEATER:
        d->tmin = 18.0;
        d->tp2 = 22.0;
        break;
    case DT_MIST:
        d->hmin = 50.0;
        d->hp = 70.0;
        d->vh = 2.0;
        break;
    default:
        break;
    }
}

/** 1 nếu đã có thiết bị mang id này trong mảng. */
static int id_exists(const struct device *devs, int n, const char *id)
{
    int i;
    for (i = 0; i < n; i++)
        if (strcmp(devs[i].id, id) == 0)
            return 1;
    return 0;
}

int dev_add(struct device *devs, int *n, int max, enum dtype t)
{
    if (t < 0 || t >= DT_COUNT || *n >= max)
        return -1;
    struct device *d = &devs[*n];
    do {
        default_dev(d, t);          /* sinh lại cho tới khi id không trùng */
    } while (id_exists(devs, *n, d->id));
    return (*n)++;
}

int dev_remove(struct device *devs, int *n, const char *id)
{
    int i;
    for (i = 0; i < *n; i++)
        if (strcmp(devs[i].id, id) == 0) {
            memmove(&devs[i], &devs[i + 1],
                    sizeof devs[0] * (size_t)(*n - i - 1));
            (*n)--;
            return 0;
        }
    return -1;
}

/**
 * Cấu hình mẫu khi chưa có file: 2 thiết bị mỗi loại, để demo có sẵn thiết bị
 * cùng loại gán cho hai chuồng khác nhau. 7 thiết bị đầu đúng thứ tự enum dtype.
 * @return số thiết bị đã tạo (tối đa `max`)
 */
static int fill_defaults(struct device *devs, int max)
{
    int n = 0, pass;
    enum dtype t;
    for (pass = 0; pass < 2; pass++)
        for (t = 0; t < DT_COUNT; t++)
            dev_add(devs, &n, max, t);
    return n;
}

/** Gán giá trị mặc định cho mọi thông số trước khi áp các `k=v` đọc từ file. */
static void set_defaults_saved(struct device *d)
{
    d->w = 0.5; d->vw = 1.0; d->vh = 2.0;
    d->tmax = 30.0; d->tp1 = 26.0;
    d->tmin = 18.0; d->tp2 = 22.0;
    d->hmin = 50.0; d->hp = 70.0;
}

/**
 * Cắt chuỗi `s` tại khoảng trắng/tab (sửa trực tiếp `s`), lưu con trỏ từng
 * từ vào `tok`. Trả số từ tìm được (tối đa `max`).
 */
static int split_ws(char *s, char **tok, int max)
{
    int n = 0;
    char *p = s;
    while (*p == ' ' || *p == '\t')
        p++;
    while (*p && n < max) {
        tok[n++] = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
        if (*p)
            *p++ = '\0';
        while (*p == ' ' || *p == '\t')
            p++;
    }
    return n;
}

int dev_load(const char *path, struct device *devs, int max)
{
    FILE *f = fopen(path, "r");
    int n = 0;
    if (f == NULL)
        return fill_defaults(devs, max);
    char line[600];
    while (n < max && fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl)
            *nl = '\0';
        if (line[0] == '\0' || line[0] == '#')
            continue;
        char *tk[16];
        int c = split_ws(line, tk, 16);
        if (c < 5)          /* check the count before touching tk[1] */
            continue;
        enum dtype t = parse_type(tk[1]);
        if (t == DT_COUNT)
            continue;
        struct device *d = &devs[n];
        memset(d, 0, sizeof *d);
        init_sched(d);
        d->type = t;
        strncpy(d->id, tk[0], DEVICE_ID_HEX);
        d->id[DEVICE_ID_HEX] = '\0';
        strncpy(d->pass, tk[2], PASS_MAX);
        d->pass[PASS_MAX] = '\0';
        d->power = (strcmp(tk[3], "OFF") == 0) ? 0 : 1;
        d->mode  = (strcmp(tk[4], "MANUAL") == 0) ? 0 : 1;
        set_defaults_saved(d);
        int i;
        /* apply defaults for this type first (so only saved keys override) */
        for (i = 5; i < c; i++)
            dev_set(d, tk[i]);
        n++;
    }
    fclose(f);
    if (n == 0)
        n = fill_defaults(devs, max);
    return n;
}

int dev_save(const char *path, struct device *devs, int n)
{
    static const char *tmp = "config.tmp";
    FILE *f = fopen(tmp, "w");
    int i;
    if (f == NULL)
        return -1;
    for (i = 0; i < n; i++) {
        struct device *d = &devs[i];
        char line[600];
        int off = snprintf(line, sizeof line, "%s %s %s %s %s",
                           d->id, dtype_name(d->type), d->pass,
                           d->power ? "ON" : "OFF", d->mode ? "AUTO" : "MANUAL");
        switch (d->type) {
        case DT_FEEDER:
            off += snprintf(line + off, sizeof line - (size_t)off, " w=%.3f",
                            d->w);
            off += snprintf(line + off, sizeof line - (size_t)off, " schedule=");
            off += write_sched_into(line + off, sizeof line - (size_t)off, d);
            break;
        case DT_DRINKER:
            off += snprintf(line + off, sizeof line - (size_t)off, " vw=%.3f",
                            d->vw);
            off += snprintf(line + off, sizeof line - (size_t)off, " schedule=");
            off += write_sched_into(line + off, sizeof line - (size_t)off, d);
            break;
        case DT_FAN:
            off += snprintf(line + off, sizeof line - (size_t)off,
                            " tmax=%.1f tp1=%.1f", d->tmax, d->tp1);
            break;
        case DT_HEATER:
            off += snprintf(line + off, sizeof line - (size_t)off,
                            " tmin=%.1f tp2=%.1f", d->tmin, d->tp2);
            break;
        case DT_MIST:
            off += snprintf(line + off, sizeof line - (size_t)off,
                            " hmin=%.1f hp=%.1f vh=%.1f", d->hmin, d->hp, d->vh);
            break;
        default:
            break;
        }
        snprintf(line + off, sizeof line - (size_t)off, "\n");
        fputs(line, f);
    }
    fclose(f);
    return rename(tmp, path);
}

/**
 * Ghi lịch hẹn giờ thành chuỗi "06:00,17:00", hoặc "-" nếu chưa có mốc nào.
 * @return số ký tự đã ghi
 */
static int write_sched_into(char *dst, size_t sz, const struct device *d)
{
    size_t off = 0;
    int i;
    if (d->nsched == 0)
        return (int)snprintf(dst, sz, "-");
    for (i = 0; i < d->nsched; i++) {
        if (i)
            off += (size_t)snprintf(dst + off, sz - off, ",");
        off += (size_t)snprintf(dst + off, sz - off, "%02d:%02d",
                                d->sched[i] / 60, d->sched[i] % 60);
    }
    return (int)off;
}

void dev_info(const struct device *d, char *out, size_t outsz)
{
    int off = snprintf(out, outsz, "%s power=%s",
                       dtype_name(d->type), d->power ? "ON" : "OFF");
    if (d->power == 0) {
        switch (d->type) {
        case DT_FAN:
        case DT_HEATER:
        case DT_MIST:
            snprintf(out + off, outsz - (size_t)off, " mode=%s running=0",
                     d->mode ? "AUTO" : "MANUAL");
            break;
        case DT_SENSOR:
            snprintf(out + off, outsz - (size_t)off, " temp=NA hum=NA");
            break;
        case DT_EGG:
            snprintf(out + off, outsz - (size_t)off, " eggs=NA");
            break;
        case DT_FEEDER:
            snprintf(out + off, outsz - (size_t)off, " w=NA total=NA");
            break;
        case DT_DRINKER:
            snprintf(out + off, outsz - (size_t)off, " vw=NA total=NA");
            break;
        default:
            out[off] = '\0';
            break;
        }
        return;
    }
    char sched[96] = "-";
    if (d->type == DT_FEEDER || d->type == DT_DRINKER)
        write_sched_into(sched, sizeof sched, d);
    switch (d->type) {
    case DT_SENSOR:
        off += snprintf(out + off, outsz - (size_t)off, " temp=%.1f hum=%.1f",
                        d->temp, d->hum);
        break;
    case DT_EGG:
        off += snprintf(out + off, outsz - (size_t)off, " eggs=%ld", d->eggs);
        break;
    case DT_FEEDER:
        off += snprintf(out + off, outsz - (size_t)off,
                        " w=%.3f schedule=%s total=%.3f", d->w, sched, d->total);
        break;
    case DT_DRINKER:
        off += snprintf(out + off, outsz - (size_t)off,
                        " vw=%.3f schedule=%s total=%.3f", d->vw, sched, d->total);
        break;
    case DT_FAN:
        off += snprintf(out + off, outsz - (size_t)off,
                        " mode=%s running=%d tmax=%.1f tp1=%.1f",
                        d->mode ? "AUTO" : "MANUAL", d->running, d->tmax, d->tp1);
        break;
    case DT_HEATER:
        off += snprintf(out + off, outsz - (size_t)off,
                        " mode=%s running=%d tmin=%.1f tp2=%.1f",
                        d->mode ? "AUTO" : "MANUAL", d->running, d->tmin, d->tp2);
        break;
    case DT_MIST:
        off += snprintf(out + off, outsz - (size_t)off,
                        " mode=%s running=%d hmin=%.1f hp=%.1f vh=%.1f",
                        d->mode ? "AUTO" : "MANUAL", d->running, d->hmin, d->hp,
                        d->vh);
        break;
    default:
        out[off] = '\0';
        break;
    }
    out[off] = '\0';
}

void dev_drop_other_tokens(struct device *d)
{
    d->ntoks = 0;
}

/**
 * Đọc lịch hẹn giờ dạng "06:00,17:00" (tối đa MAX_SCHED mốc) hoặc "-" (xóa hết).
 * @return 0 nếu hợp lệ (giờ 00-23, phút 00-59); -1 nếu sai định dạng
 */
static int parse_sched(struct device *d, const char *s)
{
    int out[MAX_SCHED];
    int n = 0;
    if (strcmp(s, "-") == 0) {
        d->nsched = 0;
        int i;
        for (i = 0; i < MAX_SCHED; i++)
            d->sched[i] = -1;
        return 0;
    }
    
    const char *p = s;
    while (*p && n < MAX_SCHED) {
        int hh, mm;
        if (sscanf(p, "%2d:%2d", &hh, &mm) != 2)
            return -1;
        if (hh > 23 || mm > 59)
            return -1;
        out[n++] = hh * 60 + mm;
        while (*p && *p != ',')
            p++;
        if (*p == ',')
            p++;
    }
    if (*p != '\0')
        return -1;
    d->nsched = n;
    int i;
    for (i = 0; i < MAX_SCHED; i++)
        d->sched[i] = i < n ? out[i] : -1;
    return 0;
}

int dev_set(struct device *d, char *kv)
{
    char *eq = strchr(kv, '=');
    if (eq == NULL)
        return 406;
    char k[32], v[64];
    size_t klen = (size_t)(eq - kv);
    if (klen == 0 || klen >= sizeof k)
        return 406;
    memcpy(k, kv, klen);
    k[klen] = '\0';
    strncpy(v, eq + 1, sizeof v - 1);
    v[sizeof v - 1] = '\0';

    if (d->type == DT_SENSOR || d->type == DT_EGG)
        return 405;

    if (strcmp(k, "schedule") == 0) {
        if (d->type != DT_FEEDER && d->type != DT_DRINKER)
            return 405;
        if (parse_sched(d, v) != 0)
            return 406;
        return 0;
    }
    double val;
    {
        char *end = NULL;
        val = strtod(v, &end);
        if (end == v || *end != '\0')
            return 406;
    }

    switch (d->type) {
    case DT_FEEDER:
        if (strcmp(k, "w") == 0) {
            if (!(val > 0 && val <= 100))
                return 406;
            d->w = val;
            return 0;
        }
        return 405;
    case DT_DRINKER:
        if (strcmp(k, "vw") == 0) {
            if (!(val > 0 && val <= 1000))
                return 406;
            d->vw = val;
            return 0;
        }
        return 405;
    case DT_FAN:
        if (strcmp(k, "tmax") == 0) {
            if (!(val >= -10 && val <= 60) || !(d->tp1 < val))
                return 406;
            d->tmax = val;
            return 0;
        }
        if (strcmp(k, "tp1") == 0) {
            if (!(val >= -10 && val <= 60) || !(val < d->tmax))
                return 406;
            d->tp1 = val;
            return 0;
        }
        return 405;
    case DT_HEATER:
        if (strcmp(k, "tmin") == 0) {
            if (!(val >= -10 && val <= 60) || !(val < d->tp2))
                return 406;
            d->tmin = val;
            return 0;
        }
        if (strcmp(k, "tp2") == 0) {
            if (!(val >= -10 && val <= 60) || !(d->tmin < val))
                return 406;
            d->tp2 = val;
            return 0;
        }
        return 405;
    case DT_MIST:
        if (strcmp(k, "hmin") == 0) {
            if (!(val >= 0 && val <= 100) || !(val < d->hp))
                return 406;
            d->hmin = val;
            return 0;
        }
        if (strcmp(k, "hp") == 0) {
            if (!(val >= 0 && val <= 100) || !(d->hmin < val))
                return 406;
            d->hp = val;
            return 0;
        }
        if (strcmp(k, "vh") == 0) {
            if (!(val > 0 && val <= 100))
                return 406;
            d->vh = val;
            return 0;
        }
        return 405;
    default:
        return 405;
    }
}
