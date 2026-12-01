@AGENTS.md

Use rtk for shell commands wherever it is installed and has a filter (git, gh, searches, cargo,
cmake/ctest, `mvn -q compile`); `mvn test` is filtered with grep instead. The rules are in
`AGENTS.md` → "Shell commands: use rtk wherever possible".
