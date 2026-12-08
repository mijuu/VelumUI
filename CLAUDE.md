# Claude instructions

The rules live in [AGENTS.md](AGENTS.md) and apply to every session. Read them first.

In short: strict C11 core, no C++ in the library or its build (optional host wrappers under
extras/ only), no host includes, no `-lvulkan`, no magic visual constants,
spring-only motion, and a change is done only when `make test` and `make snapshot` pass and you
have actually looked at the PNGs.