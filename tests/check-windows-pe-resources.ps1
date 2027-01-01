# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: check-windows-pe-resources.ps1.
#
# Static Windows PE resource inspection for the compiled openi2pd
# executables. Verifies FileVersionInfo metadata against the Win32 resource
# scripts and requires RT_VERSION, RT_GROUP_ICON and RT_ICON entries without
# executing the image. Visual appearance, GUI behavior and installer behavior
# are outside this check.
#

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string[]]$Executable,

    [string]$ExpectedVersion = '',

    [string]$VersionFile = ''
)

$ErrorActionPreference = 'Stop'

$scriptDirectory = Split-Path -Parent $MyInvocation.MyCommand.Path
$repositoryRoot = Split-Path -Parent $scriptDirectory

function Get-ExpectedVersionInfo {
    param(
        [string]$Root,
        [string]$RequestedVersion,
        [string]$RequestedFile
    )

    $rawVersion = $null
    if (-not [string]::IsNullOrWhiteSpace($RequestedVersion)) {
        $rawVersion = $RequestedVersion.Trim()
    }
    else {
        $file = $RequestedFile
        if ([string]::IsNullOrWhiteSpace($file)) {
            $file = Join-Path (Join-Path $Root 'libi2pd') 'version.h'
        }
        if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
            throw "Expected version file is missing: $file"
        }
        $text = Get-Content -LiteralPath $file -Raw
        $majorMatch = [regex]::Match($text, '(?m)^[ \t]*#define[ \t]+I2PD_VERSION_MAJOR[ \t]+([0-9]+)[ \t]*\r?$')
        $minorMatch = [regex]::Match($text, '(?m)^[ \t]*#define[ \t]+I2PD_VERSION_MINOR[ \t]+([0-9]+)[ \t]*\r?$')
        $microMatch = [regex]::Match($text, '(?m)^[ \t]*#define[ \t]+I2PD_VERSION_MICRO[ \t]+([0-9]+)[ \t]*\r?$')
        if ($majorMatch.Success -or $minorMatch.Success -or $microMatch.Success) {
            if (-not ($majorMatch.Success -and $minorMatch.Success -and $microMatch.Success)) {
                throw "Version header $file must define I2PD_VERSION_MAJOR, I2PD_VERSION_MINOR and I2PD_VERSION_MICRO"
            }
            $patchMatch = [regex]::Match($text, '(?m)^[ \t]*#define[ \t]+I2PD_VERSION_PATCH[ \t]+([0-9]+)[ \t]*\r?$')
            $patch = if ($patchMatch.Success) { [int]$patchMatch.Groups[1].Value } else { 0 }
            return [pscustomobject]@{
                VersionString = "$($majorMatch.Groups[1].Value).$($minorMatch.Groups[1].Value).$($microMatch.Groups[1].Value)"
                Parts         = @(
                    [int]$majorMatch.Groups[1].Value
                    [int]$minorMatch.Groups[1].Value
                    [int]$microMatch.Groups[1].Value
                    $patch
                )
            }
        }
        $firstLine = @($text -split '\r?\n' | Where-Object { -not [string]::IsNullOrWhiteSpace($_) } | Select-Object -First 1)
        if ($firstLine.Count -eq 0) {
            throw "Expected version file is empty: $file"
        }
        $rawVersion = $firstLine[0].Trim()
    }

    $match = [regex]::Match($rawVersion, '^(?<major>[0-9]+)\.(?<minor>[0-9]+)\.(?<micro>[0-9]+)(?:\.(?<patch>[0-9]+))?$')
    if (-not $match.Success) {
        throw "Expected version must be major.minor.micro or major.minor.micro.patch: $rawVersion"
    }
    $patchValue = if ($match.Groups['patch'].Success) { [int]$match.Groups['patch'].Value } else { 0 }
    return [pscustomobject]@{
        VersionString = "$($match.Groups['major'].Value).$($match.Groups['minor'].Value).$($match.Groups['micro'].Value)"
        Parts         = @(
            [int]$match.Groups['major'].Value
            [int]$match.Groups['minor'].Value
            [int]$match.Groups['micro'].Value
            $patchValue
        )
    }
}

if (-not ('PeResourceLoader' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Runtime.InteropServices;

public static class PeResourceLoader
{
    public const uint LOAD_LIBRARY_AS_DATAFILE = 0x00000002U;

    [UnmanagedFunctionPointer(CallingConvention.Winapi)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public delegate bool EnumResNameProc(IntPtr hModule, IntPtr lpszType, IntPtr lpszName, IntPtr lParam);

    [DllImport("kernel32.dll", EntryPoint = "LoadLibraryExW", SetLastError = true, CharSet = CharSet.Unicode, ExactSpelling = true)]
    public static extern IntPtr LoadLibraryExW(string lpFileName, IntPtr hFile, uint dwFlags);

    [DllImport("kernel32.dll", EntryPoint = "FreeLibrary", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool FreeLibrary(IntPtr hModule);

    [DllImport("kernel32.dll", EntryPoint = "EnumResourceNamesW", SetLastError = true, CharSet = CharSet.Unicode, ExactSpelling = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool EnumResourceNamesW(IntPtr hModule, IntPtr lpszType, EnumResNameProc lpEnumFunc, IntPtr lParam);

    public static string[] GetResourceNames(IntPtr hModule, int typeId)
    {
        var names = new List<string>();
        EnumResNameProc callback = (module, type, name, lParam) =>
        {
            long value = name.ToInt64();
            if (value != 0 && (value >> 16) == 0)
            {
                names.Add("#" + Convert.ToString(value & 0xFFFFL, CultureInfo.InvariantCulture));
            }
            else
            {
                names.Add(Marshal.PtrToStringUni(name) ?? string.Empty);
            }
            return true;
        };
        bool succeeded = EnumResourceNamesW(hModule, new IntPtr(typeId), callback, IntPtr.Zero);
        if (!succeeded)
        {
            int errorCode = Marshal.GetLastWin32Error();
            if (names.Count > 0 || (errorCode != 0 && errorCode != 1813))
            {
                throw new System.ComponentModel.Win32Exception(errorCode, "EnumResourceNamesW failed for resource type " + Convert.ToString(typeId, CultureInfo.InvariantCulture));
            }
        }
        GC.KeepAlive(callback);
        return names.ToArray();
    }
}
'@
}

$expected = Get-ExpectedVersionInfo -Root $repositoryRoot -RequestedVersion $ExpectedVersion -RequestedFile $VersionFile
$expectedFixed = $expected.Parts -join '.'
$expectedString = $expected.VersionString

$legalCopyright = 'Copyright (C) 2013-2026, The PurpleI2P Project; Copyright (C) 2026, David Uhden Collado'
$roles = @{
    'i2pd.exe' = [pscustomobject]@{
        FileDescription  = 'OpenI2Pd I2P router'
        InternalName     = 'i2pd'
        OriginalFilename = 'i2pd.exe'
    }
    'i2pd-tui.exe' = [pscustomobject]@{
        FileDescription  = 'OpenI2Pd terminal user interface'
        InternalName     = 'i2pd-tui'
        OriginalFilename = 'i2pd-tui.exe'
    }
    'i2pd-mail.exe' = [pscustomobject]@{
        FileDescription  = 'OpenI2Pd mail client'
        InternalName     = 'i2pd-mail'
        OriginalFilename = 'i2pd-mail.exe'
    }
    'i2pd-irc.exe' = [pscustomobject]@{
        FileDescription  = 'OpenI2Pd IRC client'
        InternalName     = 'i2pd-irc'
        OriginalFilename = 'i2pd-irc.exe'
    }
}
$resourceTypes = [ordered]@{
    'RT_VERSION'    = 16
    'RT_GROUP_ICON' = 14
    'RT_ICON'       = 3
}

$failures = [System.Collections.Generic.List[string]]::new()
Write-Output "Expected product version: $expectedString (fixed $expectedFixed)"
$checkedCount = 0
foreach ($path in @($Executable)) {
    if ([string]::IsNullOrWhiteSpace($path)) {
        $failures.Add('Executable path is empty')
        continue
    }
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        $failures.Add("Executable is missing or not a file: $path")
        continue
    }
    $fullPath = (Get-Item -LiteralPath $path).FullName
    $leaf = [System.IO.Path]::GetFileName($fullPath).ToLowerInvariant()
    $role = $roles[$leaf]
    if ($null -eq $role) {
        $failures.Add("Unsupported executable role '$leaf': $fullPath (expected i2pd.exe, i2pd-tui.exe, i2pd-mail.exe or i2pd-irc.exe)")
        continue
    }
    $checkedCount++
    Write-Output "Executable: $fullPath"
    Write-Output "  role: $leaf"
    $beforeFailures = $failures.Count
    $module = [IntPtr]::Zero
    try {
        $module = [PeResourceLoader]::LoadLibraryExW($fullPath, [IntPtr]::Zero, [PeResourceLoader]::LOAD_LIBRARY_AS_DATAFILE)
        if ($module -eq [IntPtr]::Zero) {
            $errorCode = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
            throw "LoadLibraryExW(LOAD_LIBRARY_AS_DATAFILE) failed (Win32 error $errorCode)"
        }
        $fileInfo = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($fullPath)
        $metadata = [ordered]@{
            CompanyName      = 'OpenI2Pd'
            ProductName      = 'OpenI2Pd'
            FileDescription  = $role.FileDescription
            InternalName     = $role.InternalName
            OriginalFilename = $role.OriginalFilename
            LegalCopyright   = $legalCopyright
            FileVersion      = $expectedString
            ProductVersion   = $expectedString
        }
        Write-Output "  metadata: CompanyName=$($fileInfo.CompanyName); ProductName=$($fileInfo.ProductName); FileDescription=$($fileInfo.FileDescription)"
        Write-Output "  metadata: InternalName=$($fileInfo.InternalName); OriginalFilename=$($fileInfo.OriginalFilename); LegalCopyright=$($fileInfo.LegalCopyright)"
        foreach ($field in $metadata.Keys) {
            $actualValue = $fileInfo.$field
            if ($null -eq $actualValue -or -not [string]::Equals([string]$actualValue, [string]$metadata[$field], [System.StringComparison]::Ordinal)) {
                $actualDisplay = '<missing>'
                if ($null -ne $actualValue) {
                    if ([string]::IsNullOrEmpty([string]$actualValue)) { $actualDisplay = '<empty>' }
                    else { $actualDisplay = [string]$actualValue }
                }
                $failures.Add("${fullPath}: $field expected '$($metadata[$field])', actual '$actualDisplay'")
            }
        }
        $fixedFileVersion = @(
            $fileInfo.FileMajorPart
            $fileInfo.FileMinorPart
            $fileInfo.FileBuildPart
            $fileInfo.FilePrivatePart
        ) -join '.'
        $fixedProductVersion = @(
            $fileInfo.ProductMajorPart
            $fileInfo.ProductMinorPart
            $fileInfo.ProductBuildPart
            $fileInfo.ProductPrivatePart
        ) -join '.'
        Write-Output "  versions: FileVersion=$($fileInfo.FileVersion) (fixed $fixedFileVersion); ProductVersion=$($fileInfo.ProductVersion) (fixed $fixedProductVersion)"
        if (-not [string]::Equals($fixedFileVersion, $expectedFixed, [System.StringComparison]::Ordinal)) {
            $failures.Add("${fullPath}: fixed FileVersion expected '$expectedFixed', actual '$fixedFileVersion'")
        }
        if (-not [string]::Equals($fixedProductVersion, $expectedFixed, [System.StringComparison]::Ordinal)) {
            $failures.Add("${fullPath}: fixed ProductVersion expected '$expectedFixed', actual '$fixedProductVersion'")
        }
        $resourceEvidence = [System.Collections.Generic.List[string]]::new()
        foreach ($type in $resourceTypes.Keys) {
            $typeId = [int]$resourceTypes[$type]
            $names = @([PeResourceLoader]::GetResourceNames($module, $typeId))
            $display = if ($names.Count -eq 0) { 'MISSING' } else { $names -join ',' }
            [void]$resourceEvidence.Add("$type($typeId)=$($names.Count)[$display]")
            if ($names.Count -eq 0) {
                $failures.Add("${fullPath}: missing $type ($typeId) resource")
            }
        }
        Write-Output "  resources: $($resourceEvidence -join ' ')"
    }
    catch {
        $failures.Add("${fullPath}: $($_.Exception.Message)")
    }
    finally {
        if ($module -ne [IntPtr]::Zero) {
            if (-not [PeResourceLoader]::FreeLibrary($module)) {
                $errorCode = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
                $failures.Add("${fullPath}: FreeLibrary failed (Win32 error $errorCode)")
            }
        }
    }
    if ($failures.Count -eq $beforeFailures) {
        Write-Output '  result: PASS'
    }
    else {
        Write-Output '  result: FAIL'
    }
}

if ($checkedCount -eq 0) {
    $failures.Add('No executable was checked')
}
if ($failures.Count -gt 0) {
    Write-Output "PE resource validation failed ($($failures.Count) issue(s)):"
    foreach ($failure in $failures) {
        Write-Output "  FAIL: $failure"
    }
    throw 'Windows PE resource validation failed'
}
Write-Output "PE resource validation passed for $checkedCount executable(s)."
