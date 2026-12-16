///////////////////////////////////////////////////////////////////////////////
//
// kx_diag.h - Zero-CRT opt-in diagnostic logging for vxkex-gpui extension DLLs.
//
// Active ONLY when environment variable VXKEX_GPUI_DIAG=1 is set (automatically
// enabled by VxKexGpuiSetup.exe's "Launch & Diagnose" mode). Zero overhead
// during normal execution, and preserves GetLastError() around all emissions.
//
///////////////////////////////////////////////////////////////////////////////

#ifndef VXKEX_GPUI_KX_DIAG_H
#define VXKEX_GPUI_KX_DIAG_H

#ifndef _WINDOWS_
typedef unsigned short      KX_WCHAR;
typedef unsigned long       KX_DWORD;
typedef struct _KX_GUID {
    unsigned long  Data1;
    unsigned short Data2;
    unsigned short Data3;
    unsigned char  Data4[8];
} KX_GUID;
__declspec(dllimport) KX_DWORD __stdcall GetEnvironmentVariableW(const KX_WCHAR *lpName, KX_WCHAR *lpBuffer, KX_DWORD nSize);
__declspec(dllimport) KX_DWORD __stdcall GetLastError(void);
__declspec(dllimport) void     __stdcall SetLastError(KX_DWORD dwErrCode);
__declspec(dllimport) void     __stdcall OutputDebugStringW(const KX_WCHAR *lpOutputString);
#else
typedef WCHAR KX_WCHAR;
typedef DWORD KX_DWORD;
typedef GUID  KX_GUID;
#endif

typedef struct _KxDiagBuf {
    KX_WCHAR data[512];
    int      len;
} KxDiagBuf;

static inline int KxDiagEnabled(void) {
    static int state = 0; /* 0 = uninit, 1 = off, 2 = on */
    if (state == 0) {
        KX_DWORD savedErr = GetLastError();
        KX_WCHAR val[8];
        KX_DWORD n = GetEnvironmentVariableW((const KX_WCHAR *)L"VXKEX_GPUI_DIAG", val, 8);
        SetLastError(savedErr);
        state = (n > 0 && val[0] == (KX_WCHAR)'1') ? 2 : 1;
    }
    return state == 2;
}

static inline void KxDiagInit(KxDiagBuf *b, const char *tag) {
    static const char prefix[] = "[vxkex-gpui] ";
    b->len = 0;
    for (int i = 0; prefix[i] && b->len < 508; ++i) {
        b->data[b->len++] = (KX_WCHAR)(unsigned char)prefix[i];
    }
    if (tag) {
        for (int i = 0; tag[i] && b->len < 508; ++i) {
            b->data[b->len++] = (KX_WCHAR)(unsigned char)tag[i];
        }
        if (b->len < 506) {
            b->data[b->len++] = (KX_WCHAR)':';
            b->data[b->len++] = (KX_WCHAR)' ';
        }
    }
    b->data[b->len] = 0;
}

static inline void KxDiagChar(KxDiagBuf *b, KX_WCHAR ch) {
    if (b->len < 508) {
        b->data[b->len++] = ch;
        b->data[b->len] = 0;
    }
}

static inline void KxDiagAscii(KxDiagBuf *b, const char *s) {
    if (!s) return;
    while (*s && b->len < 508) {
        b->data[b->len++] = (KX_WCHAR)(unsigned char)(*s++);
    }
    b->data[b->len] = 0;
}

static inline void KxDiagWide(KxDiagBuf *b, const KX_WCHAR *s, int maxChars) {
    if (!s) return;
    int n = 0;
    while (*s && b->len < 508 && (maxChars <= 0 || n < maxChars)) {
        b->data[b->len++] = *s++;
        ++n;
    }
    b->data[b->len] = 0;
}

static inline void KxDiagHexN(KxDiagBuf *b, unsigned long v, int digits) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; --i) {
        KxDiagChar(b, (KX_WCHAR)hex[(v >> (i * 4)) & 0xF]);
    }
}

static inline void KxDiagHex32(KxDiagBuf *b, unsigned long v) {
    KxDiagAscii(b, "0x");
    KxDiagHexN(b, v, 8);
}

static inline void KxDiagDec(KxDiagBuf *b, unsigned long v) {
    char tmp[16];
    int n = 0;
    if (v == 0) { KxDiagChar(b, (KX_WCHAR)'0'); return; }
    while (v > 0 && n < 15) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) KxDiagChar(b, (KX_WCHAR)tmp[--n]);
}

static inline void KxDiagGuid(KxDiagBuf *b, const void *pGuid) {
    if (!pGuid) { KxDiagAscii(b, "{null}"); return; }
    const KX_GUID *g = (const KX_GUID *)pGuid;
    KxDiagChar(b, (KX_WCHAR)'{');
    KxDiagHexN(b, g->Data1, 8); KxDiagChar(b, (KX_WCHAR)'-');
    KxDiagHexN(b, g->Data2, 4); KxDiagChar(b, (KX_WCHAR)'-');
    KxDiagHexN(b, g->Data3, 4); KxDiagChar(b, (KX_WCHAR)'-');
    KxDiagHexN(b, g->Data4[0], 2); KxDiagHexN(b, g->Data4[1], 2); KxDiagChar(b, (KX_WCHAR)'-');
    for (int i = 2; i < 8; ++i) KxDiagHexN(b, g->Data4[i], 2);
    KxDiagChar(b, (KX_WCHAR)'}');
}

static inline void KxDiagEmit(KxDiagBuf *b) {
    KX_DWORD savedErr = GetLastError();
    KxDiagAscii(b, "\r\n");
    OutputDebugStringW(b->data);
    SetLastError(savedErr);
}

#endif /* VXKEX_GPUI_KX_DIAG_H */
