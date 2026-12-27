/* The dispatcher queue of a thread (run-dispatcherqueue.sh).
 *
 * A game on Unity 6.3 or later asks Windows for it as it starts: the class
 * Windows.System.DispatcherQueue from RoGetActivationFactory, then
 * IDispatcherQueueStatics::GetForCurrentThread. A Windows that has no such
 * class ends the game right after Direct3D 11 is up. This asks the same way,
 * and then uses the queue as far as a game might in its first frames.
 *
 * Then two answers of the engine Meridian has shipped so far, which no game is
 * known to need: a controller made on a thread of its own, and the queue from
 * the plain function coremessaging.dll exports.
 *
 * The interfaces are written out here, so the program needs nothing but
 * combase.dll, which it loads by name as Unity's own player does not link it
 * either.
 */
#include <windows.h>
#include <stdio.h>

typedef void *HSTRING;
typedef struct { INT64 value; } TOKEN;

static HRESULT (WINAPI *pRoInitialize)(int);
static HRESULT (WINAPI *pRoGetActivationFactory)(HSTRING, REFIID, void **);
static HRESULT (WINAPI *pWindowsCreateString)(const WCHAR *, UINT32, HSTRING *);
static HRESULT (WINAPI *pWindowsDeleteString)(HSTRING);

static const GUID iid_activation_factory = {0x00000035, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID iid_queue_statics      = {0xa96d83d7, 0x9371, 0x4517, {0x92, 0x45, 0xd0, 0x82, 0x4a, 0xc1, 0x2c, 0x74}};
static const GUID iid_queue              = {0x603e88e4, 0xa338, 0x4ffe, {0xa4, 0x57, 0xa5, 0xcf, 0xb9, 0xce, 0xb8, 0x99}};
static const GUID iid_controller_statics = {0x0a6c98e0, 0x5198, 0x49a2, {0xa3, 0x13, 0x3f, 0x70, 0xd1, 0xf1, 0x3c, 0x27}};
static const GUID iid_handler            = {0xdfa2dc9c, 0x1a2d, 0x4917, {0x98, 0xf2, 0x93, 0x9a, 0xf1, 0xd6, 0xe0, 0xc8}};
static const GUID iid_unknown            = {0x00000000, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

/* Every interface here starts with IInspectable's six methods. */
#define INSPECTABLE(type) \
    HRESULT (WINAPI *QueryInterface)(type *, REFIID, void **); \
    ULONG   (WINAPI *AddRef)(type *); \
    ULONG   (WINAPI *Release)(type *); \
    HRESULT (WINAPI *GetIids)(type *, ULONG *, IID **); \
    HRESULT (WINAPI *GetRuntimeClassName)(type *, HSTRING *); \
    HRESULT (WINAPI *GetTrustLevel)(type *, int *)

typedef struct queue queue;
struct queue { const struct queue_vtbl *vtbl; };
struct queue_vtbl
{
    INSPECTABLE(queue);
    HRESULT (WINAPI *CreateTimer)(queue *, void **);
    HRESULT (WINAPI *TryEnqueue)(queue *, void *, BOOLEAN *);
    HRESULT (WINAPI *TryEnqueueWithPriority)(queue *, int, void *, BOOLEAN *);
    HRESULT (WINAPI *add_ShutdownStarting)(queue *, void *, TOKEN *);
    HRESULT (WINAPI *remove_ShutdownStarting)(queue *, TOKEN);
    HRESULT (WINAPI *add_ShutdownCompleted)(queue *, void *, TOKEN *);
    HRESULT (WINAPI *remove_ShutdownCompleted)(queue *, TOKEN);
};

typedef struct statics statics;
struct statics { const struct statics_vtbl *vtbl; };
struct statics_vtbl
{
    INSPECTABLE(statics);
    HRESULT (WINAPI *GetForCurrentThread)(statics *, queue **);
};

typedef struct controller controller;
struct controller { const struct controller_vtbl *vtbl; };
struct controller_vtbl
{
    INSPECTABLE(controller);
    HRESULT (WINAPI *get_DispatcherQueue)(controller *, queue **);
    HRESULT (WINAPI *ShutdownQueueAsync)(controller *, void **);
};

typedef struct controller_statics controller_statics;
struct controller_statics { const struct controller_statics_vtbl *vtbl; };
struct controller_statics_vtbl
{
    INSPECTABLE(controller_statics);
    HRESULT (WINAPI *CreateOnDedicatedThread)(controller_statics *, controller **);
};

typedef struct factory factory;
struct factory { const struct factory_vtbl *vtbl; };
struct factory_vtbl
{
    INSPECTABLE(factory);
    HRESULT (WINAPI *ActivateInstance)(factory *, void **);
};

/* A piece of work to hand to the queue: a delegate, which is an IUnknown with
 * one more method. */
typedef struct handler handler;
struct handler { const struct handler_vtbl *vtbl; LONG refs, ran; };
struct handler_vtbl
{
    HRESULT (WINAPI *QueryInterface)(handler *, REFIID, void **);
    ULONG   (WINAPI *AddRef)(handler *);
    ULONG   (WINAPI *Release)(handler *);
    HRESULT (WINAPI *Invoke)(handler *);
};
static HRESULT WINAPI handler_QueryInterface(handler *h, REFIID iid, void **out)
{
    if (!memcmp(iid, &iid_unknown, sizeof(GUID)) || !memcmp(iid, &iid_handler, sizeof(GUID)))
    {
        InterlockedIncrement(&h->refs);
        *out = h;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI handler_AddRef(handler *h) { return InterlockedIncrement(&h->refs); }
static ULONG WINAPI handler_Release(handler *h) { return InterlockedDecrement(&h->refs); }
static HRESULT WINAPI handler_Invoke(handler *h) { InterlockedIncrement(&h->ran); return S_OK; }
static const struct handler_vtbl handler_vtbl = { handler_QueryInterface, handler_AddRef, handler_Release, handler_Invoke };

static int wrong;

static void said(int ok, const char *what, HRESULT hr)
{
    printf("%s  %-58s 0x%08lx\n", ok ? "ok    " : "WRONG ", what, (unsigned long)hr);
    if (!ok) wrong++;
}

/* Wine answers a function it only has by name by raising this, which ends the
 * program. Seen here first, so that the reason is printed. */
static LONG CALLBACK only_a_name(EXCEPTION_POINTERS *raised)
{
    if (raised->ExceptionRecord->ExceptionCode != 0x80000100 /* EXCEPTION_WINE_STUB */) return EXCEPTION_CONTINUE_SEARCH;
    said(0, "the plain function is there in name only", (HRESULT)raised->ExceptionRecord->ExceptionCode);
    printf("Not as it should be.\n");
    fflush(stdout);
    ExitProcess(wrong);
}

/* The factory of a class, asked for as one of its interfaces. */
static HRESULT factory_of(const WCHAR *name, REFIID iid, void **out)
{
    HSTRING string = NULL;
    HRESULT hr = pWindowsCreateString(name, lstrlenW(name), &string);

    *out = NULL;
    if (FAILED(hr)) return hr;
    hr = pRoGetActivationFactory(string, iid, out);
    pWindowsDeleteString(string);
    return hr;
}

int main(void)
{
    static handler work = { &handler_vtbl, 1, 0 };
    HMODULE combase = LoadLibraryA("combase.dll");
    statics *by_statics = NULL, *by_factory = NULL;
    factory *plain = NULL;
    HRESULT (WINAPI *plain_function)(queue **);
    controller_statics *controllers = NULL;
    controller *made = NULL;
    queue *q = NULL, *again = NULL, *by_function = NULL;
    BOOLEAN taken = 0;
    TOKEN token = { 0 };
    HRESULT hr;

    pRoInitialize = (void *)GetProcAddress(combase, "RoInitialize");
    pRoGetActivationFactory = (void *)GetProcAddress(combase, "RoGetActivationFactory");
    pWindowsCreateString = (void *)GetProcAddress(combase, "WindowsCreateString");
    pWindowsDeleteString = (void *)GetProcAddress(combase, "WindowsDeleteString");
    if (!pRoInitialize || !pRoGetActivationFactory || !pWindowsCreateString || !pWindowsDeleteString)
    {
        printf("WRONG   combase.dll lacks a function this needs\n");
        return 1;
    }
    pRoInitialize(1 /* RO_INIT_MULTITHREADED */);

    /* As Unity asks. */
    hr = factory_of(L"Windows.System.DispatcherQueue", &iid_queue_statics, (void **)&by_statics);
    said(hr == S_OK && by_statics, "the class, asked for as its statics", hr);

    /* And the long way round, which has to come to the same. */
    hr = factory_of(L"Windows.System.DispatcherQueue", &iid_activation_factory, (void **)&plain);
    said(hr == S_OK && plain, "the class, asked for as a factory", hr);
    if (plain)
    {
        hr = plain->vtbl->QueryInterface(plain, &iid_queue_statics, (void **)&by_factory);
        said(hr == S_OK && by_factory, "the factory gives the statics", hr);
    }

    if (by_statics)
    {
        hr = by_statics->vtbl->GetForCurrentThread(by_statics, &q);
        said(hr == S_OK && q, "GetForCurrentThread gives a queue", hr);
    }
    if (q)
    {
        hr = q->vtbl->QueryInterface(q, &iid_queue, (void **)&again);
        said(hr == S_OK && again, "the queue says it is a dispatcher queue", hr);
        if (again) again->vtbl->Release(again);

        hr = q->vtbl->TryEnqueue(q, &work, &taken);
        said(hr == S_OK, "work is handed to the queue", hr);
        printf("        the queue said it %s the work; it has run %ld times\n", taken ? "took" : "did not take", work.ran);

        hr = q->vtbl->TryEnqueueWithPriority(q, 0 /* normal */, &work, &taken);
        said(hr == S_OK, "work is handed to it with a priority", hr);

        hr = q->vtbl->add_ShutdownStarting(q, NULL, &token);
        said(hr == S_OK, "a listener for the queue's shutdown is taken", hr);
        hr = q->vtbl->remove_ShutdownStarting(q, token);
        said(hr == S_OK, "and given back", hr);

    }

    /* What Wine had before must still be there. */
    hr = factory_of(L"Windows.System.DispatcherQueueController", &iid_controller_statics, (void **)&controllers);
    said(hr == S_OK && controllers, "DispatcherQueueController is still there", hr);

    /* The shipped engine's two answers. */
    if (controllers)
    {
        hr = controllers->vtbl->CreateOnDedicatedThread(controllers, &made);
        said(hr == S_OK && made, "a controller is made on a thread of its own", hr);
        if (made) made->vtbl->Release(made);
    }
    plain_function = (void *)GetProcAddress(LoadLibraryA("coremessaging.dll"), "GetDispatcherQueueForCurrentThread");
    if (!plain_function) said(0, "coremessaging.dll has the plain function", HRESULT_FROM_WIN32(GetLastError()));
    else
    {
        AddVectoredExceptionHandler(1, only_a_name);
        hr = plain_function(&by_function);
        said(hr == S_OK && by_function && by_function == q, "the plain function gives the same queue", hr);
    }

    printf("%s\n", wrong ? "Not as it should be." : "All right.");
    fflush(stdout);
    return wrong;
}
