// Engine breadcrumbs for finding crashes on users' machines (portable).
//
// Off unless the environment variable SURROUND_ENGINE_TRACE names a file (the Windows app sets it beside its own
// SURROUND_DEBUG log). Each line: milliseconds since the first one, the thread, the text; flushed at once, so the
// last line written before a crash survives it. On Windows it also logs memory faults (access violations and the
// like) with the module + offset of the faulting instruction and of each caller, which a PDB of the same build
// turns into function and line.
#ifndef PC_TRACE_H
#define PC_TRACE_H

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 1, 2)))
#endif
void pc_trace(const char *fmt, ...);

#endif
