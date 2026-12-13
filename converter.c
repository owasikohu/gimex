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
        if (!varint(in, &tag)) return 0;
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
        if (!varint(&in, &tag)) return 0;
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
    return 0;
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

static int call(const wchar_t *pipe, unsigned command, uint64_t session,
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
    ULONGLONG start = GetTickCount64();
    DWORD missing_delay = 5;
    for (;;)
    {
        if (CallNamedPipeW(pipe, request, length, response, capacity, &received, 3000))
        {
            uint64_t error_code = 0;
            *reply = (struct bytes){response, received};
            /* A successful pipe call can still report SESSION_FAILURE. */
            if (!received || (field(*reply, 11, 0, &error_code, NULL) && error_code))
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

static void emit_state(struct bytes reply)
{
    struct bytes preedit, segment, value, result, list, candidate;
    uint64_t consumed = 0, cursor = 0, focus = UINT64_MAX, category = 0;
    field(reply, 3, 0, &consumed, NULL);
    int has_preedit = field(reply, 5, 2, NULL, &preedit);
    if (has_preedit) field(preedit, 1, 0, &cursor, NULL);
    int has_candidates = field(reply, 14, 2, NULL, &list);
    if (has_candidates)
    {
        field(list, 1, 0, &focus, NULL);
        field(list, 3, 0, &category, NULL);
    }
    printf("state %u %llu %lld %llu\n", (unsigned)(consumed != 0),
           (unsigned long long)cursor, focus == UINT64_MAX ? -1LL : (long long)focus,
           (unsigned long long)category);
    if (field(reply, 4, 2, NULL, &result) && field(result, 2, 2, NULL, &value))
    {
        fputs("commit ", stdout);
        hex(value);
        putchar('\n');
    }
    if (has_preedit)
        while (next_field(&preedit, 2, 3, NULL, &segment))
        {
            uint64_t annotation = 0;
            if (!field(segment, 4, 2, NULL, &value)) continue;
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
}

static int interactive(const wchar_t *pipe, uint64_t session)
{
    unsigned char response[65536];
    struct bytes reply;
    char line[128];
    unsigned type, key, modifiers;
    int id;

    puts("ready");
    fflush(stdout);
    while (fgets(line, sizeof(line), stdin))
    {
        int ok;
        if (sscanf(line, "key %u %u %u", &type, &key, &modifiers) == 3 &&
            (type == 1 || type == 3) && key <= 0x10ffff && modifiers <= 7)
            ok = call(pipe, 3, session, 3, type, key, modifiers, response, sizeof(response), &reply);
        else if (sscanf(line, "select %d", &id) == 1)
            ok = call(pipe, 5, session, 4, 1, 7, (uint64_t)(int64_t)id,
                      response, sizeof(response), &reply);
        else if (!strcmp(line, "reset\n"))
            ok = call(pipe, 5, session, 4, 1, 10, 0, response, sizeof(response), &reply);
        else if (sscanf(line, "mode %u", &key) == 1 && key <= 5)
            ok = call(pipe, 5, session, 4, 1, key ? 22 : 23, key,
                      response, sizeof(response), &reply);
        else
            return 1;
        if (!ok) return 1;
        emit_state(reply);
    }
    return 0;
}

int wmain(int argc, wchar_t **argv)
{
    wchar_t path[1024], pipe[128];
    unsigned char record[2096], response[65536];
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

    if (!call(pipe, 1, 0, 0, 0, 0, 0, response, sizeof(response), &reply) ||
        !field(reply, 1, 0, &session, NULL) || !session)
    {
        fputs("Converter did not create a session\n", stderr);
        return session_mode ? 2 : 1;
    }
    if (!call(pipe, 5, session, 4, 1, 22, 1, response, sizeof(response), &reply))
    {
        if (session_mode) status = 2; /* No greeting or input yet. */
        goto done;
    }
    if (session_mode)
    {
        status = interactive(pipe, session);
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
        printf("%.*s\n", (int)value.size, value.data);
        status = 0;
    }
    else fputs("Converter did not return committed text\n", stderr);

done:
    call(pipe, 2, session, 0, 0, 0, 0, response, sizeof(response), &reply);
    return status;
}
