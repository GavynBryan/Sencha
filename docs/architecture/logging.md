# Logging

`LoggingProvider` owns every logger, every sink and the one lock between them. `Engine`
holds one by value, first in and last out. A `Logger` is a handle: a category name and a
reference to its provider. Anything may log from any thread.

## A message's path

1. `Logger::Warn` and its siblings compare the level with an atomic threshold. A message
   below it, or logged while there is no sink, is never formatted.
2. The provider takes its lock, stamps the time and a sequence number, and hands one
   `LogRecord` to each sink in turn.
3. The sink writes it before the call returns. There is no logging thread: the last lines
   before a crash are the ones that explain it, and a queue would lose them.

A sink therefore never sees two writes at once and needs no lock of its own, unless
something other than the provider also reads it. `LogHistory` is the one that does: the
console reads it from the main thread. Lock order is the provider's, then the history's.

## Rules

- **A sink must not log**, or ask for a logger, from inside `Write`. A debug build asserts;
  a release build drops the message.
- **A sink's code must outlive the provider, or its `RemoveSinks`.** A game module that adds
  its own sink has it removed by `Engine::Shutdown`, before the module is unloaded.
- **Loggers live as long as the provider**, and hold copies of their names, so a logger made
  by a module that has been unloaded still works.
- **Keep the reference where code runs every frame or tick.** `GetLogger` takes the lock
  and looks the name up.
- **Do not repeat the category in the message.** Every line already carries it.
- Work that runs on a task thread and returns a result should return its error in that
  result, as the asset stagers do, and leave the caller to log it.
- A failure that recurs every frame goes through `RepeatedFailureLog`. Give it a number of quiet
  periods when the failure comes and goes, so one bad spell is one report.
- A provider with no sinks is silent and valid. Tools and tests use one to say "nobody is
  listening".

`std::fprintf(stderr, ...)` remains for what happens before a provider exists or while the
process is aborting, and for command-line tools' usage text.

## Text

Messages quote names that came over the network or out of a file. `FormatLogLine` is the one
formatter: it spells out control characters and malformed UTF-8 as `\xNN`, and indents every
line of a message after its first, so nothing logged can drive a terminal or pass for a log
line of its own.

## Where lines go

| Sink | Goes to | When full or failing |
|---|---|---|
| `ConsoleLogSink` | standard output; Error and above to standard error | |
| `FileLogSink` | a file per run | starts the next part at 16 MiB; keeps the newest 10 files of the series |
| `LogHistory` | the newest 512 messages in memory, for the console | drops its oldest; the gap in `Sequence` shows how many |

The console itself shows a `ConsoleFeed` of the history, the newest 1024 lines. What is typed
at a console and what it answers is logged under `Console` by `LogConsoleExchange`
(`core/console/ConsoleTranscript.h`), from the overlay, a headless host's standard input and the
startup script alike, so the file keeps what an operator did. `Logger::Record` writes it whatever
the level, and the overlay's filters never hide it.

## Files

The host names a root in `EngineDebugConfig::LogRoot`; an empty one writes no file. `Engine`
opens `<root>/<application>/logs/<application>-<date>-<time>-<process>-<part>.log`, or
`<application>-server-...` when there is no local player, and logs the path it chose.

- `app` and Kyusu use the platform's user data directory, `~/.local/share/sencha` on Linux.
  `app --logs <dir|none>` overrides it. A headless host keeps logs too.
- Deleting the oldest goes by last write, within the process's own series. More than ten
  processes of one kind logging at once would delete a file still being written.
- A file that cannot be opened is a warning, and the run goes on without one. A line that
  cannot be written is reported once on standard error, and the count of lost lines is
  logged when writing works again.
- **Server logs name the addresses players connected from.** The folder is created readable
  by its owner alone. Nothing uploads it.

## Levels

`set log.level <level>` takes `debug`, `info`, `warning`, `error` or `critical`, and applies to
every sink at once; `get log.level` reads it. It starts from `debug.logLevel` in the engine config and is not saved between
runs.
