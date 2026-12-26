# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: acct-group/i2pd.
#
# Local account-group template for the i2pd service account. Gentoo
# assigns the next free system gid at merge time; the package is not
# published in the Gentoo repository.

EAPI=8

inherit acct-group

ACCT_GROUP_ID=-1
