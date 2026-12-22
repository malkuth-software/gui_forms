// Managed callbacks behind gf_callback: an [UnmanagedCallersOnly] thunk, a
// GCHandle context the library releases through the callback's release slot,
// and the no-unwind rule. An exception never crosses into the library: the
// thunk catches it and hands it to the library (dispatch.callback_failed),
// which gives it back from the call the managed code is waiting in, where
// Abi.check rethrows it. dispatch.failure_route says which call that is:
// - an ordinary call (properties.set, dispatch.run_pending, ...): the call
//   finishes and rethrows the failure;
// - an event loop (windows.run, windows.show_modal), or content on a thread
//   of its own: the failure is first offered to CallbackFailure.unhandled, as
//   Windows Forms raises Application.ThreadException. Not handled there,
//   unhandled_policy decides: by default the loop ends and rethrows it, or
//   the content ends and the next call about it does.
//
// Lifetime: the GCHandle is allocated by to_native and freed by release,
// which the library calls exactly once when it lets go of the callback
// (disconnect, the source's disposal, or after a posted callback ran). A
// to_native whose callback the library refused must be freed by the caller
// with free_unregistered; GF_STATUS_CALLBACK_FAILED is no refusal
// (Abi.accepted).
using System;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using System.Text;

namespace GuiForms.Interop;

/// <summary>A managed event or posted-callback handler; event is null for a posted callback.</summary>
public unsafe delegate void EventCallback(gf_event* @event);

/// <summary>What a callback failure nobody handled does (CallbackFailure.unhandled_policy).</summary>
public enum UnhandledCallbackPolicy
{
    /// <summary>
    /// Ends the event loop, whose run or show_modal call throws the failure;
    /// content on a thread of its own ends, and the next call about it throws.
    /// </summary>
    end_run,
    /// <summary>Ends the process at once (Environment.FailFast) with the failure.</summary>
    fail_fast,
    /// <summary>Drops the failure and lets the event loop run on.</summary>
    continue_running,
}

/// <summary>A callback failure raised from an event loop; set handled to stop the policy.</summary>
public sealed class CallbackFailureEventArgs : EventArgs
{
    public CallbackFailure failure { get; }
    public bool handled { get; set; }

    internal CallbackFailureEventArgs(CallbackFailure failure)
    {
        this.failure = failure;
    }
}

/// <summary>A managed exception that a callback threw, with the frames it was thrown under.</summary>
public sealed unsafe class CallbackFailure : Exception
{
    // An address only this load of the assembly has: a failure goes back to
    // the module that made it. One byte, kept for the process.
    private static readonly void* module_owner = NativeMemory.AllocZeroed(1);

    /// <summary>
    /// Raised on the callback's thread for a failure that would end an event
    /// loop (windows.run or windows.show_modal) or content on a thread of its
    /// own, once per failure and before anything ends. Unhandled, the failure
    /// goes to unhandled_policy. A handler that throws is itself unhandled.
    /// </summary>
    public static event EventHandler<CallbackFailureEventArgs>? unhandled;

    /// <summary>
    /// What a failure raised through unhandled and not handled does. The
    /// default is end_run, so a failing handler is never silent and the
    /// program can catch it around its run call; a program that wants Windows
    /// Forms' carry-on behaviour handles unhandled or sets continue_running.
    /// Set it before the event loop runs.
    /// </summary>
    public static UnhandledCallbackPolicy unhandled_policy { get; set; } = UnhandledCallbackPolicy.end_run;

    public ShadowFrame[] frames { get; }

    // The library's report of this failure; zero before the first edge. A
    // failure that crosses several callbacks keeps one report.
    private ulong report;
    // Whether unhandled has had it.
    private bool offered;

    private CallbackFailure(Exception inner, ShadowFrame[] frames)
        : base("a GUI.Forms callback threw: " + inner.Message, inner)
    {
        this.frames = frames;
    }

    // An exception reached a callback's edge. Runs on the callback's thread,
    // inside the thunk: nothing may escape, and the callback returns next.
    internal static void record(Exception exception)
    {
        CallbackFailure failure = exception as CallbackFailure ?? new CallbackFailure(exception, frames_here());
        gf_failure_route route = Constants.GF_FAILURE_ROUTE_NONE;
        // A refusal leaves the route as none, the answer for no caller.
        _ = Abi.dispatch.failure_route(&route);
        if (route != Constants.GF_FAILURE_ROUTE_CALL)
        {
            if (!failure.offered)
            {
                failure = offer(failure, out bool handled);
                if (handled)
                {
                    return;
                }
            }
            if (unhandled_policy == UnhandledCallbackPolicy.continue_running)
            {
                return;
            }
        }
        bool stops = route != Constants.GF_FAILURE_ROUTE_CALL && unhandled_policy == UnhandledCallbackPolicy.fail_fast;
        if (stops || !failure.give_to_library())
        {
            // No call could return it, or the program asked for this.
            Environment.FailFast(failure.Message, failure);
        }
    }

    private static ShadowFrame[] frames_here()
    {
        try
        {
            return ShadowStack.snapshot();
        }
        catch (GuiFormsException)
        {
            return Array.Empty<ShadowFrame>();
        }
    }

    // Raises unhandled; the result is the failure to go on with.
    private static CallbackFailure offer(CallbackFailure failure, out bool handled)
    {
        failure.offered = true;
        handled = false;
        EventHandler<CallbackFailureEventArgs>? handlers = unhandled;
        if (handlers == null)
        {
            return failure;
        }
        CallbackFailureEventArgs arguments = new CallbackFailureEventArgs(failure);
        try
        {
            handlers(null, arguments);
            handled = arguments.handled;
            return failure;
        }
        catch (Exception thrown)
        {
            // The handler's own exception is the one reported now.
            CallbackFailure reported = new CallbackFailure(thrown, failure.frames);
            reported.offered = true;
            return reported;
        }
    }

    // dispatch.callback_failed; false when the library did not take it.
    private bool give_to_library()
    {
        Exception thrown = InnerException ?? this;
        byte[] type = Encoding.UTF8.GetBytes(thrown.GetType().FullName ?? thrown.GetType().Name);
        byte[] message = Encoding.UTF8.GetBytes(thrown.Message);
        GCHandle held = GCHandle.Alloc(this);
        gf_status given;
        fixed (byte* type_data = type)
        fixed (byte* message_data = message)
        {
            gf_callback_failure failure = default;
            failure.struct_size = (uint)sizeof(gf_callback_failure);
            failure.owner = module_owner;
            failure.exception = (void*)GCHandle.ToIntPtr(held);
            failure.drop = &drop;
            failure.report = report;
            failure.type = Utf8.view(type_data, type.Length);
            failure.message = Utf8.view(message_data, message.Length);
            given = Abi.dispatch.callback_failed(&failure);
            if (given == Constants.GF_STATUS_OK)
            {
                report = failure.report;
            }
        }
        if (given != Constants.GF_STATUS_OK)
        {
            held.Free();
            return false;
        }
        return true;
    }

    [DebuggerStepThrough]
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void drop(void* exception)
    {
        GCHandle.FromIntPtr((IntPtr)exception).Free();
    }

    /// <summary>
    /// The managed failure of this thread's last library call, which returned
    /// status, or null. Read before any other library call, which drops it.
    /// </summary>
    internal static CallbackFailure? take_returned(gf_status status)
    {
        if (status == Constants.GF_STATUS_OK)
        {
            return null;
        }
        void* exception = null;
        ulong taken_report = 0;
        gf_status taken = Abi.dispatch.take_callback_failure(module_owner, &exception, &taken_report);
        if (taken != Constants.GF_STATUS_OK)
        {
            return null;
        }
        GCHandle held = GCHandle.FromIntPtr((IntPtr)exception);
        CallbackFailure? failure = (CallbackFailure?)held.Target;
        held.Free();
        return failure;
    }

    internal void rethrow()
    {
        ExceptionDispatchInfo.Capture(this).Throw();
    }

    /// <summary>
    /// Writes the library's report of this failure to standard error; false
    /// when it no longer has one.
    /// </summary>
    public bool write_report()
    {
        return report != 0 && Abi.dispatch.write_failure_report(report) == Constants.GF_STATUS_OK;
    }

    /// <summary>
    /// The managed failure of this thread's last library call, in an array of
    /// one, or an empty array: for a program that reads a status itself
    /// instead of passing it to Abi.check.
    /// </summary>
    public static CallbackFailure[] take_pending()
    {
        CallbackFailure? failure = take_returned(Constants.GF_STATUS_CALLBACK_FAILED);
        return failure == null ? Array.Empty<CallbackFailure>() : new[] { failure };
    }

    /// <summary>Rethrows the managed failure of this thread's last library call, if any.</summary>
    public static void rethrow_pending()
    {
        take_returned(Constants.GF_STATUS_CALLBACK_FAILED)?.rethrow();
    }
}

// [DebuggerNonUserCode]: with Just My Code, Visual Studio then stops where the
// program's own code threw, not here where the exception is caught.
[DebuggerNonUserCode]
public static unsafe class Callbacks
{
    /// <summary>A gf_callback that runs handler; the library owns its context from here.</summary>
    public static gf_callback to_native(EventCallback handler)
    {
        GCHandle context = GCHandle.Alloc(handler);
        gf_callback callback = default;
        callback.struct_size = (uint)sizeof(gf_callback);
        callback.invoke = &invoke;
        callback.release = &release;
        callback.context = (void*)GCHandle.ToIntPtr(context);
        return callback;
    }

    /// <summary>Frees the context of a callback the library refused (it never calls release then).</summary>
    public static void free_unregistered(in gf_callback callback)
    {
        GCHandle.FromIntPtr((IntPtr)callback.context).Free();
    }

    // Stepping in from the library lands in the handler, not in the thunk.
    [DebuggerStepThrough]
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void invoke(void* context, gf_event* @event)
    {
        try
        {
            EventCallback handler = (EventCallback)GCHandle.FromIntPtr((IntPtr)context).Target!;
            handler(@event);
        }
        catch (Exception exception)
        {
            CallbackFailure.record(exception);
        }
    }

    [DebuggerStepThrough]
    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
    private static void release(void* context)
    {
        try
        {
            GCHandle.FromIntPtr((IntPtr)context).Free();
        }
        catch (Exception exception)
        {
            CallbackFailure.record(exception);
        }
    }
}
