/* Secure connections (run-tls.sh): does a Windows program get an answer over
 * HTTPS, and is a bad certificate refused? Both matter: an engine that accepts
 * anything passes the first half.
 */
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>

/* The HTTP status, or minus the Windows error. */
static int get(const WCHAR *host)
{
    HINTERNET session, connection, request;
    DWORD status = 0, size = sizeof(status);
    int ret;

    session = WinHttpOpen(L"engine-test", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    connection = WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    request = WinHttpOpenRequest(connection, L"HEAD", L"/", NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
    if (WinHttpSendRequest(request, NULL, 0, NULL, 0, 0, 0) && WinHttpReceiveResponse(request, NULL)
        && WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &size, NULL))
        ret = status;
    else
        ret = -(int)GetLastError();
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return ret;
}

int main(void)
{
    static const struct { const WCHAR *host; int good; } tests[] =
    {
        { L"store.steampowered.com", 1 },
        { L"steamcdn-a.akamaihd.net", 1 },
        { L"badssl.com", 1 },   /* so that the next three fail for their certificates */
        { L"expired.badssl.com", 0 },
        { L"self-signed.badssl.com", 0 },
        { L"wrong.host.badssl.com", 0 },
    };
    int i, wrong = 0;

    for (i = 0; i < ARRAYSIZE(tests); i++)
    {
        DWORD start = GetTickCount();
        int result = get(tests[i].host), ok = (result > 0) == tests[i].good;
        printf("%-28ls %s %6d   %s   (%lu ms)\n", tests[i].host, result > 0 ? "status" : "error ", abs(result),
               ok ? "as it should be" : "WRONG", GetTickCount() - start);
        wrong += !ok;
    }
    return wrong;
}
