using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;

// runspx v1.4 uses WriteConsoleW, which requires a console rather than a redirected stream.
public static class RunspxConsole
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Coord
    {
        public short Width;
        public short Height;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct StartupInfo
    {
        public int Size;
        public IntPtr Reserved, Desktop, Title;
        public int X, Y, Width, Height, XChars, YChars, Fill, Flags;
        public short Show, ReservedSize;
        public IntPtr ReservedData, Input, Output, Error;
        public IntPtr Attributes;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct ProcessInfo
    {
        public IntPtr Process, Thread;
        public int ProcessId, ThreadId;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CreatePipe(out SafeFileHandle read, out SafeFileHandle write,
                                          IntPtr attributes, int size);
    [DllImport("kernel32.dll")]
    private static extern int CreatePseudoConsole(Coord size, SafeFileHandle input,
                                                  SafeFileHandle output, int flags, out IntPtr console);
    [DllImport("kernel32.dll")]
    private static extern void ClosePseudoConsole(IntPtr console);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool InitializeProcThreadAttributeList(IntPtr list, int count,
                                                                 int flags, ref IntPtr size);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool UpdateProcThreadAttribute(IntPtr list, int flags, IntPtr attribute,
                                                        IntPtr value, IntPtr size,
                                                        IntPtr previousValue, IntPtr returnSize);
    [DllImport("kernel32.dll")]
    private static extern void DeleteProcThreadAttributeList(IntPtr list);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool CreateProcess(string application, StringBuilder commandLine,
                                            IntPtr processAttributes, IntPtr threadAttributes,
                                            bool inheritHandles, int flags, IntPtr environment,
                                            string directory, ref StartupInfo startup, out ProcessInfo process);
    [DllImport("kernel32.dll")]
    private static extern bool CloseHandle(IntPtr handle);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern int WaitForSingleObject(IntPtr handle, int milliseconds);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool TerminateProcess(IntPtr process, int exitCode);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetExitCodeProcess(IntPtr process, out int exitCode);

    public sealed class Result
    {
        public int ExitCode;
        public bool TimedOut;
        public string Output;
    }

    public static Result Run(string executable, string arguments, string directory)
    {
        SafeFileHandle inputRead, inputWrite;
        if (!CreatePipe(out inputRead, out inputWrite, IntPtr.Zero, 0))
            throw new Win32Exception();

        using (inputRead)
        using (inputWrite)
        {
            SafeFileHandle outputRead, outputWrite;
            if (!CreatePipe(out outputRead, out outputWrite, IntPtr.Zero, 0))
                throw new Win32Exception();

            using (outputRead)
            using (outputWrite)
            using (var output = new StreamReader(new FileStream(outputRead, FileAccess.Read), Encoding.UTF8))
            {
                IntPtr console;
                int status = CreatePseudoConsole(new Coord { Width = 240, Height = 120 },
                                                inputRead, outputWrite, 0, out console);
                if (status != 0)
                    Marshal.ThrowExceptionForHR(status);

                // ConPTY owns copies of these endpoints. Its output pipe needs a reader
                // while the child runs and while ClosePseudoConsole flushes the terminal.
                inputRead.Dispose();
                outputWrite.Dispose();
                Task<string> capture = Task.Factory.StartNew(() => output.ReadToEnd());
                var result = new Result();
                try
                {
                    RunChild(console, executable, arguments, directory, result);
                }
                finally
                {
                    ClosePseudoConsole(console);
                }
                result.Output = capture.GetAwaiter().GetResult();
                return result;
            }
        }
    }

    private static void RunChild(IntPtr console, string executable, string arguments,
                                 string directory, Result result)
    {
        const int pseudoConsoleAttribute = 0x00020016;
        IntPtr size = IntPtr.Zero;
        InitializeProcThreadAttributeList(IntPtr.Zero, 1, 0, ref size);
        IntPtr attributes = Marshal.AllocHGlobal(size);
        try
        {
            if (!InitializeProcThreadAttributeList(attributes, 1, 0, ref size))
                throw new Win32Exception();
            try
            {
                if (!UpdateProcThreadAttribute(attributes, 0, (IntPtr)pseudoConsoleAttribute,
                                               console, (IntPtr)IntPtr.Size, IntPtr.Zero, IntPtr.Zero))
                    throw new Win32Exception();

                WaitForChild(StartChild(executable, arguments, directory, attributes), result);
            }
            finally
            {
                DeleteProcThreadAttributeList(attributes);
            }
        }
        finally
        {
            Marshal.FreeHGlobal(attributes);
        }
    }

    private static ProcessInfo StartChild(string executable, string arguments, string directory, IntPtr attributes)
    {
        const int extendedStartupInfo = 0x00080000;
        const int useStandardHandles = 0x00000100;
        // Null handles request the pseudoconsole's defaults even under redirected NMAKE output.
        var startup = new StartupInfo
        {
            Size = Marshal.SizeOf(typeof(StartupInfo)),
            Flags = useStandardHandles,
            Attributes = attributes
        };
        var command = new StringBuilder("\"" + executable + "\" " + arguments);
        ProcessInfo info;
        if (!CreateProcess(executable, command, IntPtr.Zero, IntPtr.Zero, false,
                           extendedStartupInfo, IntPtr.Zero, directory, ref startup, out info))
            throw new Win32Exception();
        return info;
    }

    private static void WaitForChild(ProcessInfo info, Result result)
    {
        try
        {
            const int signaled = 0;
            const int timeout = 258;
            int wait = WaitForSingleObject(info.Process, 30000);
            result.TimedOut = wait == timeout;
            if (result.TimedOut)
            {
                if (!TerminateProcess(info.Process, 1) &&
                    WaitForSingleObject(info.Process, 0) != signaled)
                    throw new Win32Exception();
                wait = WaitForSingleObject(info.Process, 5000);
            }
            if (wait == timeout)
                throw new TimeoutException("runspx did not exit after termination");
            if (wait != signaled || !GetExitCodeProcess(info.Process, out result.ExitCode))
                throw new Win32Exception();
        }
        finally
        {
            CloseHandle(info.Thread);
            CloseHandle(info.Process);
        }
    }
}
