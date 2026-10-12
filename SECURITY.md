# Security policy

## Supported versions

Security fixes are made on the latest minor release. Older versions may receive
a fix only when the change can be backported safely.

| Version | Supported |
| --- | --- |
| 1.9.x | Yes |
| 1.8.x and earlier | No |

## Report a vulnerability privately

Please do not open a public issue for a suspected vulnerability. Use
[GitHub's private vulnerability reporting form](https://github.com/Sebby1770/blackjack-ai/security/advisories/new)
instead. Include, where possible:

- the affected version, commit, platform, and build options;
- a concise description of the impact and affected component;
- reproducible steps or a minimal proof of concept; and
- any suggested mitigation or disclosure constraints.

Do not include credentials, personal information, or data from a real gambling
account. A report should use synthetic inputs and local test environments.

We aim to acknowledge a report within three business days, complete an initial
triage within seven business days, and provide a status update at least every
14 days until resolution. These are targets rather than guarantees for this
volunteer-maintained project.

## Scope and coordinated disclosure

In scope are vulnerabilities in the C++ application, policy-file parsing,
persistence and export paths, build or release automation, and the bundled web
demo. Statistical inaccuracies, strategy disagreements, and feature requests
are normally bugs rather than security issues unless they create a concrete
security impact.

Please allow time for a fix and release before public disclosure. We will credit
reporters who want attribution. We will not pursue action against good-faith
research that avoids privacy violations, service disruption, social
engineering, and access to data or systems without permission.
