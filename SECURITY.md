# Security

**Please don't report security problems in public issues.** Use **Security > Report a vulnerability** on the GitHub page of this project. Only
the maintainers can see such a report.

Helpful are the version or commit, the system, what happens, and a file or script that shows it.

There is no release yet, so only the newest state of the `main` branch gets fixes.

## Known limits

- Reading damaged or hostile files is the main risk. STEP files are read by a separate program (`vulcano-worker`) with limits on time and
  memory.
- The finished shapes stored in a `.vpart` file are read by the main program. Someone could make a file on purpose that crashes it, so only
  open parts from people you trust.
