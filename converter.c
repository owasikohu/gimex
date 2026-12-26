/* Small IPC probe for the public Mozc ipc.proto and commands.proto schemas. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct bytes {
    const unsigned char *data;
    size_t size;
};

static int varint(struct bytes *in, uint64_t *value)
{
    *value = 0;
    for (unsigned shift = 0; shift < 64 && in->size; shift += 7)
    {
        unsigned byte = *in->data++;
        --in->size;
        if (shift == 63 && byte > 1) return 0;
        *value |= (uint64_t)(byte & 127) << shift;
        if (byte < 128) return 1;
    }
    return 0;
}

/* Return the bytes inside a legacy protobuf group, excluding its closing tag. */
static int group(struct bytes *in, uint64_t number, struct bytes *body, unsigned depth)
{
    const unsigned char *start = in->data;
    if (depth == 16) return 0;
    while (in->size)
    {
        const unsigned char *end = in->data;
        uint64_t tag, length;
        if (!varint(in, &tag) || tag < 8 || tag > UINT32_MAX) return 0;
        switch (tag & 7)
        {
        case 0: if (!varint(in, &length)) return 0; continue;
        case 1: length = 8; break;
        case 2: if (!varint(in, &length)) return 0; break;
        case 3: if (!group(in, tag >> 3, body, depth + 1)) return 0; continue;
        case 4:
            if (tag >> 3 != number) return 0;
            *body = (struct bytes){start, (size_t)(end - start)};
            return 1;
        case 5: length = 4; break;
        default: return 0;
        }
        if (length > in->size) return 0;
        in->data += length;
        in->size -= length;
    }
    return 0;
}

static int next_field(struct bytes *cursor, unsigned number, unsigned wire,
                 uint64_t *value, struct bytes *data)
{
    struct bytes in = *cursor;
    while (in.size)
    {
        uint64_t tag, count;
        if (!varint(&in, &tag) || tag < 8 || tag > UINT32_MAX) return 0;
        switch (tag & 7)
        {
        case 0:
            if (!varint(&in, &count)) return 0;
            if (tag == (uint64_t)number * 8 + wire)
            {
                *cursor = in;
                *value = count;
                return 1;
            }
            continue;
        case 1: count = 8; break;
        case 2: if (!varint(&in, &count)) return 0; break;
        case 3:
        {
            struct bytes body;
            if (!group(&in, tag >> 3, &body, 0)) return 0;
            if (tag == (uint64_t)number * 8 + wire)
            {
                *cursor = in;
                *data = body;
                return 1;
            }
            continue;
        }
        case 5: count = 4; break;
        default: return 0;
        }
        if (count > in.size) return 0;
        if (tag == (uint64_t)number * 8 + wire)
        {
            *cursor = (struct bytes){in.data + count, in.size - count};
            *data = (struct bytes){in.data, (size_t)count};
            return 1;
        }
        in.data += count;
        in.size -= count;
    }
    // Field zero cannot occur. A scan for it only succeeds at a clean EOF.
    return number == 0;
}

static int field(struct bytes in, unsigned number, unsigned wire,
                 uint64_t *value, struct bytes *data)
{
    return next_field(&in, number, wire, value, data);
}

static DWORD encode(unsigned char *out, uint64_t value)
{
    DWORD size = 0;
    while (value >= 128)
    {
        out[size++] = (value & 127) | 128;
        value >>= 7;
    }
    out[size++] = (unsigned char)value;
    return size;
}

static int send_command(int omit_suggestions, const wchar_t *pipe, unsigned command, uint64_t session,
                unsigned nested_field, unsigned key_field, unsigned key, uint64_t argument,
                unsigned char *response, DWORD capacity, struct bytes *reply)
{
    unsigned char request[48] = {8, command};
    DWORD length = 2, received;
    if (session)
    {
        request[length++] = 16;
        length += encode(request + length, session);
    }
    if (nested_field)
    {
        unsigned char nested[24];
        DWORD size = 0;
        nested[size++] = key_field * 8;
        size += encode(nested + size, key);
        if (nested_field == 4)
        {
            if (key == 22 || key == 23 || key == 5 || key == 7)
            {
                nested[size++] = key == 7 ? 16 : 24; /* mode or candidate ID */
                size += encode(nested + size, argument);
            }
        }
        else
        {
            /* KeyEvent.modifier_keys. */
            for (unsigned bit = 1; bit <= 4; bit <<= 1)
                if (argument & bit)
                {
                    nested[size++] = 32;
                    nested[size++] = bit;
                }
        }
        request[length++] = nested_field * 8 + 2;
        request[length++] = size;
        memcpy(request + length, nested, size);
        length += size;
    }
    if (omit_suggestions)
    {
        request[length++] = 14 * 8; /* Input.request_suggestion */
        request[length++] = 0;
    }
    ULONGLONG start = GetTickCount64();
    DWORD missing_delay = 5;
    for (;;)
    {
        if (CallNamedPipeW(pipe, request, length, response, capacity, &received, 3000))
        {
            uint64_t error_code = 0;
            *reply = (struct bytes){response, received};
            /* A successful pipe call can still report SESSION_FAILURE. */
            if (!received || !field(*reply, 0, 0, NULL, NULL) ||
                (field(*reply, 11, 0, &error_code, NULL) && error_code))
            {
                fputs("Converter session unavailable\n", stderr);
                return 0;
            }
            return 1;
        }
        DWORD error = GetLastError();
        /* Wine may briefly have no pipe instance between requests. Only
           retry open failures, never a broken pipe after a possible write. */
        if (error == ERROR_FILE_NOT_FOUND && missing_delay <= 80 &&
            GetTickCount64() - start < 250)
        {
            Sleep(missing_delay);
            missing_delay *= 2;
            continue;
        }
        if (error != ERROR_PIPE_BUSY || GetTickCount64() - start >= 2500)
        {
            fprintf(stderr, "Converter IPC command %u: Windows error %lu\n", command,
                    (unsigned long)error);
            return 0;
        }
        Sleep(20);
    }
}

#define call(...) send_command(0, __VA_ARGS__)

static void hex(struct bytes value)
{
    static const char digits[] = "0123456789abcdef";
    char buf[1024];
    while (value.size)
    {
        size_t n = value.size < sizeof(buf) / 2 ? value.size : sizeof(buf) / 2;
        for (size_t i = 0; i < n; ++i)
        {
            buf[2 * i] = digits[value.data[i] >> 4];
            buf[2 * i + 1] = digits[value.data[i] & 15];
        }
        fwrite(buf, 2, n, stdout);
        value.data += n;
        value.size -= n;
    }
}

static int emit_state(struct bytes reply)
{
    struct bytes preedit, segment, value, result, list, candidate;
    uint64_t consumed = 0, cursor = 0, focus = UINT64_MAX, category = 0;
    int has_consumed = field(reply, 3, 0, &consumed, NULL);
    int has_preedit = field(reply, 5, 2, NULL, &preedit);
    int has_result = field(reply, 4, 2, NULL, &result);
    if (!has_consumed && !has_preedit && !has_result && !field(reply, 13, 2, NULL, &value))
        return 0;
    if (has_result && (!field(result, 2, 2, NULL, &value) || !value.size)) return 0;
    if (has_preedit && (!field(preedit, 0, 0, NULL, NULL) ||
        !field(preedit, 1, 0, &cursor, NULL) || !field(preedit, 2, 3, NULL, &segment))) return 0;
    int has_candidates = field(reply, 14, 2, NULL, &list);
    if (has_candidates)
    {
        field(list, 1, 0, &focus, NULL);
        field(list, 3, 0, &category, NULL);
    }
    printf("state %u %llu %lld %llu\n", (unsigned)(consumed != 0),
           (unsigned long long)cursor, focus == UINT64_MAX ? -1LL : (long long)focus,
           (unsigned long long)category);
    if (has_result)
    {
        fputs("commit ", stdout);
        hex(value);
        putchar('\n');
    }
    if (has_preedit)
        while (next_field(&preedit, 2, 3, NULL, &segment))
        {
            uint64_t annotation = 0;
            if (!field(segment, 4, 2, NULL, &value)) return 0;
            field(segment, 3, 0, &annotation, NULL);
            printf("segment %llu ", (unsigned long long)annotation);
            hex(value);
            putchar('\n');
        }
    if (has_candidates)
        while (next_field(&list, 2, 2, NULL, &candidate))
        {
            uint64_t id;
            if (!field(candidate, 1, 0, &id, NULL) ||
                !field(candidate, 4, 2, NULL, &value)) continue;
            printf("candidate %d ", (int32_t)id);
            hex(value);
            putchar('\n');
        }
    puts(".");
    fflush(stdout);
    return 1;
}

// "えもじ" yields over 1,700 candidates. CallNamedPipeW cannot retry
// truncated responses without repeating the key. Keep large buffers off
// the Wine stack. CLI and interactive mode are mutually exclusive.
enum { RESPONSE_SIZE = 1024 * 1024, HISTORY_LIMIT = 128 };
static unsigned char response[RESPONSE_SIZE];

struct action {
    unsigned command, nested, type, key;
    uint64_t argument;
};

static int parse_action(const char *line, struct action *a)
{
    unsigned type, key, modifiers;
    int id;
    if (sscanf(line, "key %u %u %u", &type, &key, &modifiers) == 3 &&
        (type == 1 || type == 3) && key <= 0x10ffff && modifiers <= 7)
        *a = (struct action){3, 3, type, key, modifiers};
    else if (sscanf(line, "select %d", &id) == 1)
        *a = (struct action){5, 4, 1, 7, (uint64_t)(int64_t)id};
    else if (!strcmp(line, "reset\n"))
        *a = (struct action){5, 4, 1, 10, 0};
    else if (sscanf(line, "mode %u", &key) == 1 && key <= 5)
        *a = (struct action){5, 4, 1, key ? 22 : 23, key};
    else return 0;
    return 1;
}

static int begin_session(const wchar_t *pipe, uint64_t *session)
{
    unsigned char control[65536];
    struct bytes reply;
    *session = 0;
    return call(pipe, 1, 0, 0, 0, 0, 0, control, sizeof(control), &reply) &&
           field(reply, 1, 0, session, NULL) && *session &&
           call(pipe, 5, *session, 4, 1, 22, 1, control, sizeof(control), &reply);
}

static int end_session(const wchar_t *pipe, uint64_t *session)
{
    unsigned char control[65536];
    struct bytes reply;
    if (!*session) return 1;
    if (!call(pipe, 2, *session, 0, 0, 0, 0, control, sizeof(control), &reply)) return 0;
    *session = 0;
    return 1;
}

static int same_field(struct bytes a, struct bytes b, unsigned number)
{
    struct bytes x = {0}, y = {0};
    return field(a, number, 2, NULL, &x) == field(b, number, 2, NULL, &y) &&
           x.size == y.size && (!x.size || !memcmp(x.data, y.data, x.size));
}

/* With Wine 11 and 3.35.6350.0, an active session at the 15 s cleanup
   can shut down the entire Converter. session.ipc is written on startup.
   Use its age once, then use monotonic time to schedule a short break. */
enum { CLEANUP_MS = 15000, LEAD_MS = 180, TAIL_MS = 100 };

static ULONGLONG next_cleanup(FILETIME written)
{
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a = {.LowPart = now.dwLowDateTime, .HighPart = now.dwHighDateTime};
    ULARGE_INTEGER b = {.LowPart = written.dwLowDateTime, .HighPart = written.dwHighDateTime};
    ULONGLONG age = a.QuadPart >= b.QuadPart ? (a.QuadPart - b.QuadPart) / 10000 : 0;
    return GetTickCount64() + CLEANUP_MS - age % CLEANUP_MS;
}

struct lease {
    const wchar_t *pipe;
    uint64_t *session;
    const wchar_t *path;
    FILETIME written;
    int failed;
};

static int same_server(const struct lease *lease)
{
    WIN32_FILE_ATTRIBUTE_DATA info;
    return GetFileAttributesExW(lease->path, GetFileExInfoStandard, &info) &&
           !CompareFileTime(&lease->written, &info.ftLastWriteTime);
}

static VOID CALLBACK release_idle(PVOID data, BOOLEAN fired)
{
    (void)fired;
    struct lease *lease = data;
    if (!end_session(lease->pipe, lease->session)) lease->failed = 1;
    // The input thread is blocked in fgets. Tell Fcitx now, before the
    // next keystroke. No response can be emitted until the timers join.
    if (lease->failed) {
        puts("offline");
        fflush(stdout);
    }
}

static VOID CALLBACK refresh_idle(PVOID data, BOOLEAN fired)
{
    (void)fired;
    struct lease *lease = data;
    if (lease->failed || *lease->session) return;
    if (!same_server(lease) || !begin_session(lease->pipe, lease->session)) lease->failed = 1;
    release_idle(data, fired);
}

static int interactive(const wchar_t *pipe, uint64_t *session, const wchar_t *path, FILETIME written)
{
    struct lease lease = {pipe, session, path, written, 0};
    ULONGLONG cleanup = next_cleanup(written);
    int replayable = 1;
    static unsigned char snapshot[RESPONSE_SIZE];
    struct bytes reply, previous = {snapshot, 0};
    struct action history[HISTORY_LIMIT], action;
    size_t count = 0;
    char line[128];

    if (!end_session(pipe, session)) return 2;
    puts("ready");
    fflush(stdout);
    for (;;)
    {
        ULONGLONG now = GetTickCount64();
        HANDLE release = NULL, refresh = NULL;
        if (replayable)
        {
            // Serialize callbacks on the timer thread. Release only once;
            // keep-alives must never inherit the pre-cleanup deadline.
            if (*session && (now + LEAD_MS >= cleanup ||
                !CreateTimerQueueTimer(&release, NULL, release_idle, &lease,
                                       (DWORD)(cleanup - LEAD_MS - now), 0, WT_EXECUTEINTIMERTHREAD)))
            {
                release = NULL;
                if (!end_session(pipe, session)) return 1;
            }
            if (!CreateTimerQueueTimer(&refresh, NULL, refresh_idle, &lease,
                                       (DWORD)(cleanup + 5000 > now ? cleanup + 5000 - now : 0),
                                       2 * CLEANUP_MS, WT_EXECUTEINTIMERTHREAD))
                refresh = NULL;
        }
        char *input = fgets(line, sizeof(line), stdin);
        // Join both callbacks before touching the session or leaving this stack.
        if (release) DeleteTimerQueueTimer(NULL, release, INVALID_HANDLE_VALUE);
        if (refresh) DeleteTimerQueueTimer(NULL, refresh, INVALID_HANDLE_VALUE);
        if (lease.failed || (!*session && !same_server(&lease))) return 1;
        if (!input) return 0;
        if (!parse_action(line, &action)) return 1;

        now = GetTickCount64();
        while (now >= cleanup + TAIL_MS) cleanup += CLEANUP_MS;
        if (replayable && now + LEAD_MS >= cleanup)
        {
            if (!end_session(pipe, session)) return 1;
            now = GetTickCount64();
            if (now + 25 >= cleanup && now < cleanup + TAIL_MS)
            {
                Sleep((DWORD)(cleanup + TAIL_MS - now));
                cleanup += CLEANUP_MS;
            }
        }
        // Fcitx handles direct input locally. Finish any composition before
        // switching. Command 23 does not return a normal conversion frame.
        if (action.command == 5 && action.key == 23)
            action = (count || !replayable) ? (struct action){3, 3, 3, 5, 0}
                                            : (struct action){5, 4, 1, 10, 0};
        if (action.command == 5 && action.key == 10) count = 0; // reset
        int restore = !*session;
        if (restore && !begin_session(pipe, session)) return 1;
        for (size_t i = restore ? 0 : count; i <= count; ++i)
        {
            struct action a = i == count ? action : history[i];
            int intermediate = i + 1 < count && a.command == 3 && a.type == 1;
            if (!send_command(intermediate, pipe, a.command, *session, a.nested,
                              a.type, a.key, a.argument, response, sizeof(response), &reply))
                return 1;
            if (i == count) break;
            struct bytes result;
            if (field(reply, 4, 2, NULL, &result)) return 1;
            if (i + 1 == count)
            {
                struct bytes list;
                uint64_t focus;
                int selected = field(previous, 14, 2, NULL, &list) && field(list, 1, 0, &focus, NULL);
                if (!same_field(previous, reply, 5) ||
                    ((selected || (action.command == 5 && action.key == 7)) &&
                     !same_field(previous, reply, 14))) return 1;
            }
        }

        struct bytes preedit, result;
        int composing = field(reply, 5, 2, NULL, &preedit);
        int committed = field(reply, 4, 2, NULL, &result);
        if (!composing)
        {
            count = 0;
            replayable = 1;
        }
        else
        {
            // Never replay a partial commit. A new letter may both finalize
            // the previous conversion and start an independent composition.
            if (committed && action.command == 3 && action.type == 1)
            {
                count = 0;
                replayable = 1;
            }
            else if (committed || count == HISTORY_LIMIT) replayable = 0;
            if (replayable)
            {
                history[count++] = action;
                memcpy(snapshot, reply.data, reply.size);
                previous.size = reply.size;
            }
        }
        if (!emit_state(reply)) {
            fputs("Invalid Converter output\n", stderr);
            return 1;
        }
        if (!composing && !end_session(pipe, session)) return 1;
    }
}

int wmain(int argc, wchar_t **argv)
{
    wchar_t path[1024], pipe[128];
    unsigned char record[2096];
    struct bytes key, reply, result, value;
    DWORD length;
    uint64_t session;
    int status = 1;

    int select = argc == 3 && !wcscmp(argv[2], L"--select");
    int session_mode = argc == 2 && !wcscmp(argv[1], L"--session");
    if (!session_mode && ((argc != 2 && !select) || !argv[1][0] || wcslen(argv[1]) > 64 ||
        wcsspn(argv[1], L"abcdefghijklmnopqrstuvwxyz") != wcslen(argv[1])))
    {
        fputs("Expected 1 to 64 lowercase ASCII letters\n", stderr);
        return 1;
    }

    DWORD expanded = ExpandEnvironmentStringsW(
        L"%USERPROFILE%\\AppData\\LocalLow\\Google\\Google Japanese Input\\session.ipc",
        path, sizeof(path) / sizeof(*path));
    if (!expanded || expanded > sizeof(path) / sizeof(*path)) return 1;
    HANDLE file = CreateFileW(path, GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE)
    {
        if (session_mode) return 2;
        fprintf(stderr, "Cannot open Converter session.ipc (Windows error %lu)\n",
                (unsigned long)GetLastError());
        return 1;
    }
    FILETIME written = {0};
    GetFileTime(file, NULL, NULL, &written);
    BOOL read = ReadFile(file, record, sizeof(record), &length, NULL);
    CloseHandle(file);
    if (!read || !field((struct bytes){record, length}, 1, 2, NULL, &key) ||
        (key.size != 32 && key.size != 40))
    {
        fputs("Invalid Converter session.ipc\n", stderr);
        return 1;
    }
    for (size_t i = 0; i < key.size; ++i)
        if (!key.data[i] || !strchr("0123456789abcdef", key.data[i]))
        {
            fputs("Invalid Converter IPC key\n", stderr);
            return 1;
        }
    const wchar_t prefix[] = L"\\\\.\\pipe\\googlejapaneseinput.";
    wcscpy(pipe, prefix);
    size_t offset = wcslen(prefix);
    for (size_t i = 0; i < key.size; ++i) pipe[offset + i] = key.data[i];
    wcscpy(pipe + offset + key.size, L".session");

    if (!begin_session(pipe, &session))
    {
        if (!end_session(pipe, &session)) return 1;
        return session_mode ? 2 : 1;
    }
    if (session_mode)
    {
        status = interactive(pipe, &session, path, written);
        goto done;
    }
    for (const wchar_t *keycode = argv[1]; *keycode; ++keycode)
        if (!call(pipe, 3, session, 3, 1, *keycode, 0, response, sizeof(response), &reply)) goto done;
    if (!call(pipe, 3, session, 3, 3, 4, 0, response, sizeof(response), &reply)) goto done;
    if (select)
    {
        struct bytes list, candidate;
        uint64_t id;
        char choice[32];
        size_t count = 0;
        uint64_t ids[256];

        if (field(reply, 14, 2, NULL, &list))
            while (count < sizeof(ids) / sizeof(*ids) &&
                   next_field(&list, 2, 2, NULL, &candidate))
            {
                if (!field(candidate, 1, 0, &id, NULL) ||
                    !field(candidate, 4, 2, NULL, &value)) continue;
                ids[count++] = id;
                hex(value);
                putchar('\n');
            }
        puts(".");
        fflush(stdout);
        if (!fgets(choice, sizeof(choice), stdin) || choice[0] == '\n')
        {
            status = 0;
            goto done;
        }
        char *end;
        unsigned long index = strtoul(choice, &end, 10);
        if (*end != '\n' || index >= count) goto done;
        if (!call(pipe, 5, session, 4, 1, 7, ids[index], response, sizeof(response), &reply))
            goto done;
    }
    if (!select || !field(reply, 4, 2, NULL, &result))
        if (!call(pipe, 3, session, 3, 3, 5, 0, response, sizeof(response), &reply)) goto done;
    if (field(reply, 4, 2, NULL, &result) && field(result, 2, 2, NULL, &value))
    {
        // Bypass Wine's byte-wise console code page conversion. Redirected
        // output remains UTF-8, including the Fcitx-independent CLI pipeline.
        HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD mode, written;
        if (GetConsoleMode(out, &mode))
        {
            int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                        (const char *)value.data, (int)value.size, NULL, 0);
            if (!n) goto done;
            wchar_t *text = malloc((n + 2) * sizeof(*text));
            if (!text) goto done;
            int converted = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                                (const char *)value.data, (int)value.size, text, n);
            text[n] = L'\r';
            text[n + 1] = L'\n';
            BOOL ok = converted == n && WriteConsoleW(out, text, n + 2, &written, NULL)
                      && written == (DWORD)n + 2;
            free(text);
            if (!ok) goto done;
        }
        else if (printf("%.*s\n", (int)value.size, value.data) < 0) goto done;
        status = 0;
    }
    else fputs("Converter did not return committed text\n", stderr);

done:
    return end_session(pipe, &session) ? status : 1;
}
