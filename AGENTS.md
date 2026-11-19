# Project Rules
- Never use `xxd` to manually parse XEX headers. Use Python (`struct`) or `xextool`.
- Work in small milestones: inspect directory structure first, write findings to `NOTES.md`, then proceed.
- When using Ghidra/PyGhidra headless, write a Python script to disk first and execute it via `analyzeHeadless`.
- Always check command syntax before running bash tools (e.g. `0x02`, never `x02`).