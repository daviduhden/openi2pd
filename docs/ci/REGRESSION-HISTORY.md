<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Reading previous results

The [regression register](../BUILD-REGRESSIONS.md) distinguishes historical
job failures from later source changes. The [Linux run on 6a67a2fbd](https://github.com/daviduhden/openi2pd/actions/runs/52628963199)
included successful mixed-router jobs on OpenSSL 3 and 4. Those jobs
predate the new SAM probe and trust admission changes. The
[Windows run](https://github.com/daviduhden/openi2pd/actions/runs/52628969197)
had a successful manual build step for documentation. Neither observation
establishes a complete platform pass. Match each [pending check](PENDING-VALIDATIONS.md)
to its actual source SHA, job, inputs and artifact before updating coverage.
