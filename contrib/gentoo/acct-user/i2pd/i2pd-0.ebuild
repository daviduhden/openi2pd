# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: acct-user/i2pd.
#
# Local account template for the i2pd service account. The account is a
# non-login system user whose recorded home is the preserved data path.
# The package is not published in the Gentoo repository.

EAPI=8

inherit acct-user

ACCT_USER_ID=-1
ACCT_USER_GROUPS=( i2pd )
ACCT_USER_HOME=/var/lib/i2pd
ACCT_USER_SHELL=/sbin/nologin
