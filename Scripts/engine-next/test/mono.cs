// Keeps Mono compiling on many threads and then quits in the middle of it.
// Every Run<T> with a new T is new code: Mono compiles it, and the first call
// from one new method to another writes the address into the caller, which is
// the write FEX treats specially.
//
//   mono.exe <threads> <milliseconds> [1 = Environment.Exit instead of returning]
using System;
using System.Reflection;
using System.Threading;

struct Pair<A, B> { public A a; public B b; }

static class Program
{
    static int compiled, wrong;
    static volatile bool leaving;

    static int Leaf<T>(int n) { return n + 1; }
    static int Middle<T>(int n) { return Leaf<T>(n) + Leaf<Pair<T, int>>(n); }
    public static int Run<T>(int n) { return Middle<T>(n) + Middle<Pair<T, T>>(n); }

    static void Work(object seed)
    {
        MethodInfo run = typeof(Program).GetMethod("Run");
        Type[] simple = { typeof(byte), typeof(short), typeof(int), typeof(long), typeof(float), typeof(double), typeof(char), typeof(bool) };
        var random = new Random((int)seed);
        while (true)
        {
            Type type = simple[random.Next(simple.Length)];
            for (int depth = random.Next(1, 6); depth > 0; depth--)
                type = typeof(Pair<,>).MakeGenericType(type, simple[random.Next(simple.Length)]);
            var call = (Func<int, int>)Delegate.CreateDelegate(typeof(Func<int, int>), run.MakeGenericMethod(type));
            if (call(1) != 8) Interlocked.Increment(ref wrong);
            Interlocked.Increment(ref compiled);
            try { if (random.Next(4) == 0) new Thread(() => { }) { IsBackground = true }.Start(); }
            catch (SystemException) when (leaving) { return; }      // Mono starts no thread once it is shutting down
        }
    }

    static int Main(string[] args)
    {
        for (int i = 0; i < int.Parse(args[0]); i++)
            new Thread(Work) { IsBackground = true }.Start(i);
        Thread.Sleep(int.Parse(args[1]));
        Console.WriteLine("{0} compiled, {1} wrong", compiled, wrong);
        leaving = true;
        if (args.Length > 2 && args[2] == "1") Environment.Exit(0);
        return 0;
    }
}
