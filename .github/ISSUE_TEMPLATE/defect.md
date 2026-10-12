---
name: Defect
about: Something behaves wrong today - a crash, a leak, a freeze, a desync
title: '<scope>: fix '
labels: bug
---

<!-- Title: `<scope>: <summary in lowercase imperative>`, the scope being the component that owns
     the broken path. An em-dash clause carries the specifics, as in
     "skin_engine: fix skin teardown - stale binding table, leaked widget user_data".

     Do not assert a root cause the body has not established. If the evidence does not support
     the diagnosis, the issue is what the code actually does - a suspicion promoted to a cause
     hands a later audit an unprovable criterion. -->

## Summary

<!-- One paragraph: what breaks, under what conditions. -->

## Why it matters

<!-- The user-visible failure: frozen screen, torn panel, watchdog reset, desynced serial stream,
     heap exhausted over a session. Name the symptom someone would report. Do not restate the
     Summary here. -->

## Current behaviour

<!-- One numbered finding per concrete defect, each with `path/file.c` L31-57 and what goes wrong
     in it. Two findings with the same cause and the same fix are one finding with two pointers.

     Say whether it reproduces from the simulation or a host test - a reproducible defect is one
     somebody can fix without hardware. If an existing test should have caught it and does not,
     explain why it cannot see the symptom; that explanation is usually the real content. -->

### 1. <First concrete defect>

### 2. <Second>

## Proposed fix

<!-- Helpers to add, utilities already in the repo that cover part of it, and the call-site
     changes. Being explicit about what needs no new code keeps the fix from growing.
     If step one is "measure it", say so plainly rather than guessing the cause. -->

## Acceptance criteria

<!-- Closeable from a branch: a test that fails against the pre-fix code, a symbol that no longer
     exists, a number read off the device via a log line the firmware already emits. Never
     "attach the logs to this issue" - no branch can satisfy that, so the audit returns
     unverifiable forever. Leave the boxes unchecked.

     Check quantities against the hardware before asserting them: the ESP32-S3 here has 512 KB of
     internal SRAM, with PSRAM configured in fw/sdkconfig.defaults. A figure that cannot be true
     discredits the rest of a sound issue. -->

- [ ] <...>

## Out of scope (follow-ups)

<!-- What you found and deliberately left. Each one is a candidate for a follow-up stub, which
     belongs in Backlog with no estimate until someone refines it. -->
