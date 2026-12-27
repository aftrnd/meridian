/* Does a datagram's TOS, with its ECN bits, and its TTL reach a Windows
 * program? Valve's networking asks for them. 1000 datagrams to itself on
 * 127.0.0.1, with IP_RECVTOS, IP_RECVECN and IP_RECVTTL set, and what
 * WSARecvMsg hands back for each. Another thread sends each one just as this
 * one asks for it, so that some arrive while Wine is still taking the
 * question: those lost their TOS. Exit 0 when all three came every time. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <stdio.h>

#ifndef IP_RECVECN
#define IP_RECVECN 50
#endif

#define ROUNDS 1000

static SOCKET s;
static struct sockaddr_in to;
static volatile LONG asked = -1;    /* the round whose datagram is asked for now */

static DWORD WINAPI sender(void *arg)
{
    LONG round, wait;

    for (round = 0; round < ROUNDS; round++)
    {
        while (asked < round) YieldProcessor();
        for (wait = 0; wait < round % 100 * 50; wait++) YieldProcessor();
        if (sendto(s, "x", 1, 0, (struct sockaddr *)&to, sizeof(to)) != 1) return 1;
    }
    return 0;
}

int main(void)
{
    WSADATA wsa;
    int len = sizeof(to), on = 1, tos = 0x29, seen_tos, seen_ecn, seen_ttl, round, short_of = 0;
    GUID id = WSAID_WSARECVMSG;
    LPFN_WSARECVMSG recv_msg = NULL;
    DWORD got, bytes;
    char data[8], control[256];
    WSABUF buffer = { sizeof(data), data };
    WSAMSG msg = {0};
    WSACMSGHDR *c;

    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return 2;
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s == INVALID_SOCKET || bind(s, (struct sockaddr *)&to, sizeof(to)) ||
        getsockname(s, (struct sockaddr *)&to, &len)) return 2;
    if (setsockopt(s, IPPROTO_IP, IP_RECVTOS, (char *)&on, sizeof(on)) ||
        setsockopt(s, IPPROTO_IP, IP_RECVECN, (char *)&on, sizeof(on)) ||
        setsockopt(s, IPPROTO_IP, IP_RECVTTL, (char *)&on, sizeof(on)) ||
        setsockopt(s, IPPROTO_IP, IP_TOS, (char *)&tos, sizeof(tos)))
    {
        printf("setsockopt failed: %d\n", WSAGetLastError());
        return 2;
    }
    if (WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &id, sizeof(id), &recv_msg, sizeof(recv_msg),
                 &got, NULL, NULL) || !recv_msg) return 2;
    if (!CreateThread(NULL, 0, sender, NULL, 0, NULL)) return 2;

    for (round = 0; round < ROUNDS; round++)
    {
        msg.lpBuffers = &buffer;
        msg.dwBufferCount = 1;
        msg.Control.buf = control;
        msg.Control.len = sizeof(control);
        msg.dwFlags = 0;
        seen_tos = seen_ecn = seen_ttl = -1;
        asked = round;
        if (recv_msg(s, &msg, &bytes, NULL, NULL))
        {
            printf("WSARecvMsg failed: %d\n", WSAGetLastError());
            return 2;
        }
        for (c = WSA_CMSG_FIRSTHDR(&msg); c; c = WSA_CMSG_NXTHDR(&msg, c))
        {
            int value = *(int *)WSA_CMSG_DATA(c);
            if (c->cmsg_level != IPPROTO_IP) continue;
            if (c->cmsg_type == IP_TOS) seen_tos = value;
            else if (c->cmsg_type == IP_ECN) seen_ecn = value;
            else if (c->cmsg_type == IP_TTL) seen_ttl = value;
        }
        if (seen_tos == tos && seen_ecn == (tos & 3) && seen_ttl > 0) continue;
        if (!short_of++)
            printf("datagram %d: TOS %#x (sent %#x), ECN %d (sent %d), TTL %d\n",
                   round, seen_tos, tos, seen_ecn, tos & 3, seen_ttl);
    }
    printf("datagrams with their TOS, ECN and TTL: %d of %d\n", ROUNDS - short_of, ROUNDS);
    closesocket(s);
    WSACleanup();
    return short_of ? 1 : 0;
}
