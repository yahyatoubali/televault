# Security Policy

## Reporting a vulnerability

TeleVault is an encryption tool, and I take security reports seriously.

Please do **not** open a public issue for a security vulnerability.

Report privately, by either route:

- GitHub's private vulnerability reporting: the "Report a vulnerability" button under
  this repository's **Security** tab, or
- Email: **yahya@yahyatoubali.me** — please put `TeleVault security` in the subject line.

Please include, as far as you can:

- The version or commit you tested, and your platform.
- A description of the issue and its security impact.
- Steps to reproduce, or a proof of concept.
- Any logs or files that help — with your own keys, passwords, and Telegram data removed.

## What to expect

- I aim to acknowledge a report within 5 working days.
- I will tell you whether I can reproduce it and, if I accept it, when a fix is expected.
- Please give me a reasonable chance to release a fix before disclosing publicly.
  If we disagree on timing, say so in your report and we will settle a date together.
- I will credit you in the release notes for the fix, unless you ask not to be named.

## Scope

In scope: the TeleVault code in this repository — its encryption and key handling,
file and index handling, the Telegram client layer as TeleVault uses it, and the
install and update paths this repository ships.

Out of scope: Telegram itself and the upstream TDLib library (report those to their
own projects — though I still want to hear if TeleVault's use of them is the problem),
issues in third-party dependencies that do not affect TeleVault as shipped, and
anything requiring an already-compromised machine or a user's own Telegram account.

There is no bug bounty. TeleVault is a personal open-source project; what I can offer
is prompt attention, an honest assessment, and credit.
