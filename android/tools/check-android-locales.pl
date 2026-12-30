#!/usr/bin/env perl
# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: check android locales.
#
# Compile-free locale contract check. Verifies the supported resource
# directories, locales_config, Gradle filters, Fastlane allowlist,
# catalog key/array/plural parity, positional placeholder parity,
# untranslated English fallbacks, numeric range typography,
# non-translatable identifier handling and the per-app locale override
# boundary. It never runs Gradle or a device.
#

use strict;
use warnings;
use 5.016;
use Carp       qw(croak);
use File::Find qw(find);
use File::Spec;
use Getopt::Long qw(GetOptions);

my @languages    = qw(en es ru zh-CN);
my %language_dir = (
    'en'    => 'values',
    'es'    => 'values-es',
    'ru'    => 'values-ru',
    'zh-CN' => 'values-zh-rCN'
);
my %allowed_store = map { $_ => 1 } qw(en-US es-ES ru-RU zh-CN);

# The checker is run from the repository root by CI and from android/ by
# hand. Probe the known layout instead of trusting the current
# directory.
my $root_arg;
GetOptions( 'root=s' => \$root_arg )
  or die "usage: $0 [--root ANDROID_DIRECTORY]\n";
die "usage: $0 [--root ANDROID_DIRECTORY]\n" if @ARGV;
my $root =
    defined $root_arg         ? $root_arg
  : -d 'android/app/src/main' ? 'android'
  :                             '.';
my $res = File::Spec->catdir( $root, qw(app src main res) );
my @errors;

sub fail {
    my @parts = @_;
    return push @errors, join( '', @parts ) . "\n";
}

# A catalog is read once per section (strings, plurals), so an encoding
# defect would otherwise be reported twice for the same file.
my %encoding_reported;

sub fail_encoding {
    my ( $kind, $path, $line ) = @_;
    my $key = "$kind\0$path";
    return if $encoding_reported{$key}++;
    return fail( defined $line ? "$kind in $path:$line" : "$kind in $path" );
}

sub read_file {
    my ($path) = @_;
    open( my $fh, '<:raw', $path ) or croak "open $path: $!";
    local $/ = undef;
    my $text = <$fh>;
    close($fh);

    # Encoding defects are recorded instead of aborting so one run
    # reports every affected file rather than only the first. A CRLF
    # line ending is reported with the first offending line: a Windows
    # checkout without the repository .gitattributes rule produces the
    # same defect in every catalog, so the diagnostic names the location
    # and the checkout, not only a file list.
    fail_encoding( 'BOM', $path ) if $text =~ /^\xEF\xBB\xBF/x;
    if ( ( my $offset = index( $text, "\r\n" ) ) >= 0 ) {
        my $prefix = substr( $text, 0, $offset );
        my $line   = 1 + ( $prefix =~ tr/\n// );
        fail_encoding( 'CRLF line ending', $path, $line );
    }
    return $text;
}

sub catalog {
    my ($path) = @_;
    my $xml = read_file($path);
    my ( %strings, %attrs );
    while ( $xml =~ /<string\s+([^>]*?)>(.*?)<\/string>/sgx ) {
        my ( $raw_attrs, $value ) = ( $1, $2 );
        next unless $raw_attrs =~ /\bname="([^"]+)"/x;
        my $name = $1;
        fail("duplicate string $name in $path") if exists $strings{$name};
        $strings{$name} = $value;
        $attrs{$name}   = $raw_attrs;
    }
    return ( \%strings, \%attrs );
}

sub plurals {
    my ($path) = @_;
    my $xml = read_file($path);
    my %out;
    while ( $xml =~ /<plurals\s+name="([^"]+)"[^>]*>(.*?)<\/plurals>/sgx ) {
        my ( $name, $body ) = ( $1, $2 );
        fail("duplicate plurals $name in $path") if exists $out{$name};
        my %quantity;
        while ( $body =~ /<item\s+quantity="([^"]+)"[^>]*>(.*?)<\/item>/sgx ) {
            fail("duplicate $path plurals $name quantity=$1")
              if exists $quantity{$1};
            $quantity{$1} = $2;
        }
        $out{$name} = \%quantity;
    }
    return \%out;
}

sub arrays {
    my ($path) = @_;
    my $xml = read_file($path);
    my ( %items, %attrs );
    while ( $xml =~ /<string-array\s+([^>]*?)>(.*?)<\/string-array>/sgx ) {
        my ( $raw_attrs, $body ) = ( $1, $2 );
        next unless $raw_attrs =~ /\bname="([^"]+)"/x;
        my $name = $1;
        fail("duplicate string-array $name in $path") if exists $items{$name};
        my @list;
        while ( $body =~ /<item(?:\s[^>]*)?>(.*?)<\/item>/sgx ) {
            push @list, $1;
        }
        $items{$name} = \@list;
        $attrs{$name} = $raw_attrs;
    }
    return ( \%items, \%attrs );
}

# Android resolves each resource by type and name across the whole
# configuration. A feature can move its strings without moving the
# translations. Detect a duplicate before merging either definition.
sub collect_values {
    my ( $tag, $kind, $read ) = @_;
    my $dir = File::Spec->catdir( $res, $language_dir{$tag} );
    my ( %items, %attributes, %origin );
    return ( \%items, \%attributes ) unless -d $dir;
    opendir( my $dh, $dir ) or croak "opendir($dir): $!";
    my @files = sort grep { /[.]xml\z/x } readdir($dh);
    closedir($dh);
    for my $file (@files) {
        my $path = File::Spec->catfile( $dir, $file );
        next unless -f $path;
        my ( $values, $attrs ) = $read->($path);
        for my $key ( sort keys %$values ) {
            if ( exists $origin{$key} ) {
                fail("duplicate $kind $key in $path and $origin{$key}");
                next;
            }
            $origin{$key} = $path;
            $items{$key}  = $values->{$key};
            $attributes{$key} = $attrs->{$key} if defined $attrs;
        }
    }
    return ( \%items, \%attributes );
}

sub placeholders {
    my ($value) = @_;
    my @matches = ( $value =~ /%(?:\d+\$)?[-+ 0#]*\d*(?:\.\d+)?[sd]/gx );
    return join( ',', sort @matches );
}

sub ascii_digit_range {
    my ($value) = @_;
    return $value =~ /\d-\d/x;
}

sub non_positional_placeholder {
    my ($value) = @_;
    return $value =~ /%(?!%|\d+\$)[-+ 0#]*\d*(?:\.\d+)?[sdif]/x;
}

# A translated catalog entry that still equals the English source is a
# fallback gap unless every ASCII word is a technical token, a unit, a
# language endonym or a shared Spanish spelling. URLs and the managed
# profile TLS policy literal are identifiers, not prose.
sub untranslated_english {
    my ( $name, $source, $value ) = @_;
    return 0 unless $value eq $source;
    return 0 if $value =~ m{://}x;
    return 0 if $name  =~ /^pref_language_/x;
    return 0 if $value eq 'TLS (off, listener, system)';

    my $rest = $value;
    $rest =~ s/%\d+\$[-+ 0#]*\d*(?:\.\d+)?[sdif]//gx;
    $rest =~ s/\\n//gx;
    my %neutral = map { lc($_) => 1 } qw(
      B GiB KiB MiB s d h m min ID TLS NTCP2 SSU2 IPv4 IPv6
      visible General Error Normal No Torrent Torrents Tracker Trackers
    );
    while ( $rest =~ /([A-Za-z][A-Za-z0-9]*)/gx ) {
        return 1 unless $neutral{ lc $1 };
    }
    return 0;
}

sub check_resource_directories {
    if ( !-d $res ) {
        print "FAIL: Android resource directory not found\n";
        exit 1;
    }
    opendir( my $dh, $res ) or croak "opendir($res): $!";
    my @value_dirs = grep { /^values(?:-|$)/x } readdir($dh);
    closedir($dh);
    for my $dir ( sort @value_dirs ) {
        next if $dir eq 'values';

        # Configuration qualifiers are not locales and are legitimate
        # siblings.
        next if $dir =~ /^values-(?:night|sw\d+dp|w\d+dp|v\d+)$/x;
        fail("unsupported locale resource directory: res/$dir")
          unless $dir eq 'values-es'
          || $dir eq 'values-ru'
          || $dir eq 'values-zh-rCN';
    }
    return;
}

sub check_string_catalogs {
    my ( $base, $base_attrs ) = @_;

    for my $name ( sort keys %$base ) {
        fail("ASCII hyphen range in values string $name")
          if ascii_digit_range( $base->{$name} );
    }
    my %translations;
    for my $tag (qw(es ru zh-CN)) {
        my $path =
          File::Spec->catfile( $res, $language_dir{$tag}, 'strings.xml' );
        fail("missing locale catalog $path") unless -f $path;
        next                                 unless -f $path;
        my ($translated) = collect_values( $tag, 'string', \&catalog );
        $translations{$tag} = $translated;
        for my $name ( sort keys %$base ) {
            next if $base_attrs->{$name} =~ /translatable="false"/x;
            fail("missing $tag string $name")
              unless exists $translated->{$name};
        }
        for my $name ( sort keys %$translated ) {
            if ( !exists $base->{$name} ) {
                fail("extra $tag string $name");
                next;
            }
            fail("translatable=false key $name present in $tag")
              if $base_attrs->{$name} =~ /translatable="false"/x;
            my $want = placeholders( $base->{$name} );
            my $got  = placeholders( $translated->{$name} );
            fail("placeholder mismatch for $tag:$name ($want != $got)")
              if $want ne $got;
            fail("ASCII hyphen range in $tag string $name")
              if ascii_digit_range( $translated->{$name} );
            fail("untranslated $tag string $name")
              if untranslated_english( $name, $base->{$name},
                $translated->{$name} );
        }
    }
    return \%translations;
}

# Plural resources must exist in every catalog with exactly the
# quantities the language actually uses, and keep the same placeholders
# as the base form. Android selects only `other` for Chinese cardinal
# plurals; requiring a synthetic `one` entry creates an unused-resource
# Lint warning. Spanish also requires many on the current SDK.
sub check_base_plurals {
    my ( $base_plurals, $quantities ) = @_;
    for my $name ( sort keys %$base_plurals ) {
        for my $quantity (@$quantities) {
            fail("missing en plurals $name quantity=$quantity")
              unless exists $base_plurals->{$name}{$quantity};
        }
        my $want = placeholders( $base_plurals->{$name}{other} // '' );
        for my $quantity ( sort keys %{ $base_plurals->{$name} } ) {
            fail("unsupported en plurals $name quantity=$quantity")
              unless grep { $_ eq $quantity } @$quantities;
            my $value = $base_plurals->{$name}{$quantity};
            fail("ASCII hyphen range in en plurals $name:$quantity")
              if ascii_digit_range($value);
            fail("non-positional placeholder in en plurals $name:$quantity")
              if non_positional_placeholder($value);
            my $got = placeholders($value);
            fail( "placeholder mismatch for en plurals $name:$quantity",
                " ($want != $got)" )
              if $want ne $got;
        }
    }
    return;
}

sub check_plural_catalogs {
    my ($base_plurals) = @_;

    my %plural_counts = (
        en      => [qw(one other)],
        es      => [qw(one many other)],
        ru      => [qw(one few many other)],
        'zh-CN' => [qw(other)]
    );
    check_base_plurals( $base_plurals, $plural_counts{en} );
    for my $tag (qw(es ru zh-CN)) {
        my $path =
          File::Spec->catfile( $res, $language_dir{$tag}, 'strings.xml' );
        next unless -f $path;
        my ($translated) = collect_values( $tag, 'plurals', \&plurals );
        for my $name ( sort keys %$base_plurals ) {
            fail("missing $tag plurals $name")
              unless exists $translated->{$name};
            next unless exists $translated->{$name};
            for my $quantity ( @{ $plural_counts{$tag} } ) {
                fail("missing $tag plurals $name quantity=$quantity")
                  unless exists $translated->{$name}{$quantity};
            }
            my $want = placeholders( $base_plurals->{$name}{other} // '' );
            for my $quantity ( sort keys %{ $translated->{$name} } ) {
                fail("unsupported $tag plurals $name quantity=$quantity")
                  unless grep { $_ eq $quantity } @{ $plural_counts{$tag} };
                my $value = $translated->{$name}{$quantity};
                my $got   = placeholders($value);
                fail( "placeholder mismatch for $tag plurals $name:$quantity",
                    " ($want != $got)" )
                  if $want ne $got;
                fail("ASCII hyphen range in $tag plurals $name:$quantity")
                  if ascii_digit_range($value);
                fail(
                    "non-positional placeholder in $tag plurals $name:$quantity"
                ) if non_positional_placeholder($value);
                fail("untranslated $tag plurals $name quantity=$quantity")
                  if exists $base_plurals->{$name}{$quantity}
                  && untranslated_english( "plurals.$name.$quantity",
                    $base_plurals->{$name}{$quantity}, $value );
            }
        }
        for my $name ( sort keys %$translated ) {
            fail("extra $tag plurals $name")
              unless exists $base_plurals->{$name};
        }
    }
    return;
}

sub check_base_arrays {
    my ( $base_arrays, $base_attrs ) = @_;
    check_theme_choices( $base_arrays, $base_attrs );

    for my $name ( sort keys %$base_arrays ) {
        next if $base_attrs->{$name} =~ /translatable="false"/x;
        my $items = $base_arrays->{$name};
        for my $index ( 0 .. $#$items ) {
            fail("ASCII hyphen range in values array $name:$index")
              if ascii_digit_range( $items->[$index] );
            fail("non-positional placeholder in values array $name:$index")
              if non_positional_placeholder( $items->[$index] );
        }
    }
    return;
}

# Android persists tokens by index. Moving a label in a split resource
# file must not cause Light, Dark or OLED to store a different value.
sub check_theme_choices {
    my ( $base_arrays, $attrs ) = @_;
    my @tokens = qw(system light dark oled);
    my @labels = map { '@string/pref_theme_' . $_ } @tokens;
    for my $pair (
        [ 'pref_theme_values', \@tokens ],
        [ 'pref_theme_labels', \@labels ]
      )
    {
        my ( $key, $expected ) = @$pair;
        my $items = $base_arrays->{$key} // [];
        if ( @$items != @$expected ) {
            fail("missing or reordered theme choices in $key");
            next;
        }
        for my $index ( 0 .. $#$expected ) {
            my $value = $items->[$index];
            $value =~ s/\A\s+|\s+\z//gx;
            fail("missing or reordered theme choices in $key")
              if $value ne $expected->[$index];
        }
    }
    fail('pref_theme_values must be translatable=false')
      unless ( $attrs->{pref_theme_values} // '' ) =~
      / \b translatable="false" /x;
    fail('theme labels must inherit translated strings')
      if ( $attrs->{pref_theme_labels} // '' ) =~
      / \b translatable="false" /x;
    return;
}

sub check_array_catalogs {
    my ( $base_arrays, $base_attrs ) = @_;
    check_base_arrays( $base_arrays, $base_attrs );
    for my $tag (qw(es ru zh-CN)) {
        my $path =
          File::Spec->catfile( $res, $language_dir{$tag}, 'strings.xml' );
        next unless -f $path;
        my ($translated) = collect_values( $tag, 'string-array', \&arrays );
        for my $name ( sort keys %$base_arrays ) {
            next if $base_attrs->{$name} =~ /translatable="false"/x;
            # An array of references inherits its labels from the
            # translated strings. Its order must match the value array.
            my $labels = $base_arrays->{$name};
            if ( @{$labels}
                && !grep { !m{\A\s*\@string/\w+\s*\z}x } @{$labels} )
            {
                fail("localized override of reference array $name in $tag")
                  if exists $translated->{$name};
                next;
            }
            fail("missing $tag array $name")
              unless exists $translated->{$name};
            next unless exists $translated->{$name};
            my $want_items = $base_arrays->{$name};
            my $got_items  = $translated->{$name};
            fail(
                "array item count mismatch for $tag array $name (",
                scalar(@$want_items) . " != " . scalar(@$got_items) . ")"
            ) if scalar(@$want_items) != scalar(@$got_items);
            my $limit =
                scalar(@$want_items) < scalar(@$got_items)
              ? scalar(@$want_items)
              : scalar(@$got_items);
            for my $index ( 0 .. $limit - 1 ) {
                my $want = placeholders( $want_items->[$index] );
                my $got  = placeholders( $got_items->[$index] );
                fail(
"placeholder mismatch for $tag array $name:$index ($want != $got)"
                ) if $want ne $got;
                fail("ASCII hyphen range in $tag array $name:$index")
                  if ascii_digit_range( $got_items->[$index] );
                fail("non-positional placeholder in $tag array $name:$index")
                  if non_positional_placeholder( $got_items->[$index] );
            }
        }
        for my $name ( sort keys %$translated ) {
            if ( !exists $base_arrays->{$name} ) {
                fail("extra $tag array $name");
                next;
            }
            fail("translatable=false key $name present in $tag")
              if $base_attrs->{$name} =~ /translatable="false"/x;
        }
    }
    return;
}

# Android formatting is positional so a translated word order is safe. A
# bare %s/%d would bind to the first argument regardless of the
# sentence, so any non-positional conversion in the source catalog or a
# translation is a defect even when the current word order happens to
# work.
sub check_positional_placeholders {
    my ( $base, $translations ) = @_;

    for my $name ( keys %$base ) {
        fail("non-positional placeholder in values string $name")
          if non_positional_placeholder( $base->{$name} );
    }
    for my $tag ( keys %{$translations} ) {
        for my $name ( keys %{ $translations->{$tag} } ) {
            fail("non-positional placeholder in $tag string $name")
              if non_positional_placeholder( $translations->{$tag}{$name} );
        }
    }
    return;
}

sub check_locale_configuration {
    if ( !-f File::Spec->catfile( $res, qw(xml locales_config.xml) ) ) {
        fail("missing res/xml/locales_config.xml");
    }
    else {
        my $xml =
          read_file( File::Spec->catfile( $res, qw(xml locales_config.xml) ) );
        my @locales = ( $xml =~ /<locale\s+android:name="([^"]+)"/gx );
        fail("locales_config must declare en, es, ru, zh-CN")
          unless join( ',', @locales ) eq join( ',', @languages );
    }

    my $manifest = read_file(
        File::Spec->catfile( $root, qw(app src main AndroidManifest.xml) ) );
    fail("AndroidManifest.xml does not declare localeConfig")
      unless $manifest =~ /android:localeConfig="\@xml\/locales_config"/x;
    fail("AndroidManifest.xml lacks AppCompat auto-store service")
      unless $manifest =~ /AppLocalesMetadataHolderService/;

    my $gradle =
      read_file( File::Spec->catfile( $root, qw(app build.gradle) ) );
    if ( $gradle =~ /androidResources\s*\{(.*?)\}/sx ) {
        my $block   = $1;
        my @filters = ( $block =~ /localeFilters\s*\+=\s*\[([^\]]*)\]/sx );
        my $joined  = join( '', @filters );
        my @tags    = ( $joined =~ /["']([^"']+)["']/gx );
        fail("Gradle localeFilters must be en, es, ru, zh-rCN")
          unless join( ',', @tags ) eq 'en,es,ru,zh-rCN';
    }
    else {
        fail("Gradle androidResources block missing");
    }

    opendir( my $fdh, "$root/fastlane/metadata/android" )
      or croak "open fastlane metadata: $!";
    my @store_dirs =
      grep { /^[A-Za-z]/x && -d "$root/fastlane/metadata/android/$_" }
      readdir($fdh);
    closedir($fdh);
    for my $dir (@store_dirs) {
        fail("unsupported Fastlane locale $dir") unless $allowed_store{$dir};
    }

    my $prefs = read_file(
        File::Spec->catfile( $res, qw(values preferences_i2pd_options.xml) ) );
    for my $array (
        qw(pref_language_values pref_bandwidth_values pref_loglevel_values))
    {
        fail("$array must be translatable=false")
          unless $prefs =~
          /<string-array\s+name="$array"[^>]*translatable="false"/sx;
    }
    return;
}

# A process-wide locale override would change every activity and defeat
# the per-app AppCompat selection, so it is rejected in production
# sources. Whole-line comments are skipped and trailing // comments
# stripped so a documented example cannot fail the check; text inside a
# block comment that also carries code is still inspected.
sub check_locale_overrides {
    my $framework_override = qr{ updateConfiguration | Locale\.setDefault }x;
    find(
        {
            no_chdir => 1,
            wanted   => sub {
                return unless /\.(?:java|cpp|h)$/x;
                my $path = $_;
                scan_source_lines(
                    $path,
                    sub {
                        my ( $text, $line ) = @_;
                        return if $text =~ m{^\s*(?://|/\*|\*)}x;
                        my $code = $text =~ s{//.*$}{}rx;
                        fail("unsafe process-locale override in $path:$line")
                          if $code =~
                          /$framework_override | I2PD_JNI\.setLanguage/x;
                        return;
                    }
                );
                return;
            }
        },
        "$root/app/src/main"
    );
    return;
}

sub scan_source_lines {
    my ( $path, $inspect ) = @_;
    open( my $fh, '<', $path ) or return;
    my $line = 0;
    while ( my $text = <$fh> ) {
        $inspect->( $text, ++$line );
    }
    close($fh);
    return;
}

# Framework references belong to Android, so the negative lookbehind
# excludes them from checks against the app catalog.
sub check_resource_references {
    my ( $tree, $base, $base_plurals, $check_xml_refs ) = @_;
    my $java_string = qr{ (?<!android\.) R\.string\. ([A-Za-z0-9_]+) }x;
    my $java_plural = qr{ (?<!android\.) R\.plurals\. ([A-Za-z0-9_]+) }x;
    my $xml_string  = qr{ \@string/ ([A-Za-z0-9_]+) }x;
    find(
        {
            no_chdir => 1,
            wanted   => sub {
                return unless /\.(?:java|xml)$/x;
                my $path = $_;
                scan_source_lines(
                    $path,
                    sub {
                        my ($text) = @_;
                        while ( $text =~ /$java_string/gx ) {
                            my $name = $1;
                            fail(
"missing string resource R.string.$name in $path"
                            ) unless exists $base->{$name};
                        }
                        while ( $text =~ /$java_plural/gx ) {
                            my $name = $1;
                            fail(
"missing plural resource R.plurals.$name in $path"
                            ) unless exists $base_plurals->{$name};
                        }
                        if ($check_xml_refs) {
                            while ( $text =~ /$xml_string/gx ) {
                                my $name = $1;
                                fail(
"missing string resource \@string/$name in $path"
                                ) unless exists $base->{$name};
                            }
                        }
                        return;
                    }
                );
                return;
            }
        },
        $tree
    );
    return;
}

check_resource_directories();
my $base_path = File::Spec->catfile( $res, qw(values strings.xml) );
fail("missing locale catalog $base_path") unless -f $base_path;
my ( $base, $base_attrs ) = collect_values( 'en', 'string', \&catalog );
my $translations = check_string_catalogs( $base, $base_attrs );
my ($base_plurals) = collect_values( 'en', 'plurals', \&plurals );
check_plural_catalogs($base_plurals);
my ( $base_arrays, $base_array_attrs ) =
  collect_values( 'en', 'string-array', \&arrays );
check_array_catalogs( $base_arrays, $base_array_attrs );
check_positional_placeholders( $base, $translations );
check_locale_configuration();
check_locale_overrides();
check_resource_references( "$root/app/src/main", $base, $base_plurals, 1 );

# Instrumentation and JVM tests also reference resources.
for my $tree ( "$root/app/src/androidTest", "$root/app/src/test" ) {
    next unless -d $tree;
    check_resource_references( $tree, $base, $base_plurals, 0 );
}

if (@errors) {
    print STDERR for @errors;
    print STDERR
      "FAIL: Android locale catalogs are incomplete or inconsistent\n";
    exit 1;
}
print
"OK: Android en/es/ru/zh-CN catalogs, placeholders, metadata and locale policy are consistent\n";

=head1 NAME

check-android-locales.pl - verify the Android locale catalogs and policy

=head1 SYNOPSIS

    perl android/tools/check-android-locales.pl

The script uses F<android/app/src/main> when it exists and the current
directory otherwise, so it runs either from the repository root or from
F<android/>. C<--root> selects an Android directory explicitly and is used by
the isolated checker regression fixtures.

=head1 DESCRIPTION

Compile-free locale contract for the Java 25 Android app. It verifies:

=over 4

=item *

the locale resource directories: only F<values>, F<values-es>, F<values-ru>
and F<values-zh-rCN> are accepted next to the legitimate configuration
qualifiers, so a stray F<values-zh> cannot silently serve Traditional Chinese;

=item *

catalog parity across XML files in each locale directory, including
duplicate definitions, string, plural and
string-array keys and item counts, that a C<translatable="false"> key is not
translated, that no translated key is missing or extra, and that a
translation is not an English fallback except for technical tokens, units,
URLs, endonyms, shared Spanish spellings and the literal managed-profile TLS
policy tokens;

=item *

positional placeholders in the source catalog and in every translation, with
plural resources present in each catalog and using exactly the quantity forms
the language needs (C<one>/C<other>, plus C<many> for Spanish,
C<few>/C<many> for Russian, and
C<other> only for Chinese), and with ASCII hyphen numeric ranges rejected in
favor of the typographic en dash;

=item *

C<res/xml/locales_config.xml> declaring exactly C<en, es, ru, zh-CN>, the
manifest C<localeConfig> reference and the AppCompat auto-store service, and
the Gradle C<localeFilters> list C<en, es, ru, zh-rCN>;

=item *

the Fastlane store-metadata locale directories, the
C<pref_*_values> arrays marked untranslatable, the ordered theme tokens
and their label references, every C<R.string>,
C<R.plurals> and C<@string> reference resolving in the source catalog, and
the absence of a process-wide locale override in production sources.

=back

=head1 OUTPUT AND EXIT STATUS

Each defect is printed on STDERR, followed by a C<FAIL:> summary, and the exit
status is 1. A clean run prints one C<OK:> line on STDOUT and exits 0. A
missing resource directory reports C<FAIL:> on STDOUT and also exits 1; an
unreadable manifest, Gradle file, preferences file or Fastlane metadata
directory aborts through C<croak> (typically status 255). Numeric range,
untranslated fallback, array item count and unsupported plural-quantity
diagnostics name the locale, resource kind and key or quantity.

A byte-order mark or a CRLF line ending is reported once per file, with the
first offending line for CRLF, as in C<CRLF line ending in PATH:LINE>. That
is a checkout hygiene defect rather than a translation defect: catalogs are
stored with LF and the repository F<.gitattributes> pins C<eol=lf> so a
Windows working tree is not reported as broken.

=head1 FILE FORMAT

XML is matched with regular expressions rather than a parser, because only
core modules are allowed: string, plural and string-array bodies are compared
verbatim and placeholders are extracted with a positional-aware pattern.
Java, XML and C++ sources are scanned for resource references after comment
stripping. Duplicate plural names and duplicate quantities are rejected.

=head1 DEPENDENCIES

Core Perl only (strict, warnings, Carp, File::Find, File::Spec,
Getopt::Long, 5.016). No Gradle, AAPT2, Lint or device is involved.

=head1 SECURITY AND PORTABILITY

Read-only and offline: no Gradle invocation, no APK inspection, no network.
Diagnostics name files and resource identifiers only and never contain a
credential or a user-supplied string value.
