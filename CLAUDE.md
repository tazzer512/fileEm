@AGENTS.md

Use rtk for shell commands wherever it is installed and has a filter (git, gh, searches, cmake/ctest). The rules are
in `AGENTS.md` → "Shell commands: use rtk wherever possible". Build and test at low priority with at most 2 jobs
(`AGENTS.md` → "Building without freezing the machine").
