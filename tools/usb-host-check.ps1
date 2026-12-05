<#
.SYNOPSIS
  Inspect, and optionally format, the data volume of a Windows-style vPod.

.DESCRIPTION
  A Windows iPod disk is an MBR with a type-0 firmware entry at sector 63 and
  a FAT32 data partition after it.  This script reads the MBR and the data
  volume directly.  It never initialises, cleans or repartitions the disk:
  doing that would remove the firmware entry and the media's relationship to
  the running firmware.  -Format formats only the existing FAT32 partition.

  Windows' built-in FAT32 formatter refuses volumes larger than 32 GB, which
  is why a real 80/160 GB iPod is restored by iTunes rather than by Explorer.
  For a larger vPod, use iTunes/Apple Devices' restore path or a FAT32 tool
  that supports the full size; this script stops before writing in that case.

  Run in an elevated PowerShell.  The disk must be a USB disk, must not be the
  boot or system disk, and must already carry the type-0 entry at sector 63.

.PARAMETER DiskNumber
  The Windows disk number (Get-Disk), for example 3.

.PARAMETER Format
  Format the existing FAT32 partition in place.  Without this switch the
  script only inspects and prints the layout.

.PARAMETER Label
  Volume label for -Format.  The iPod default is IPOD.

.PARAMETER FirmwareFile
  Optional firmware image.  When supplied, the bytes at sector 63 are
  compared with it before and after the format.

.EXAMPLE
  .\usb-host-check.ps1 -DiskNumber 3

.EXAMPLE
  .\usb-host-check.ps1 -DiskNumber 3 -Format -FirmwareFile .\firmware.bin
#>
[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'High')]
param(
    [Parameter(Mandatory = $true)]
    [int]$DiskNumber,

    [switch]$Format,

    [string]$Label = 'IPOD',

    [string]$FirmwareFile
)

$ErrorActionPreference = 'Stop'
$Sector = 512
$FirmwareLba = 63

function Read-RawBytes {
    param([string]$Path, [long]$Offset, [int]$Length)
    $stream = [System.IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
    try {
        $buffer = New-Object byte[] $Length
        $stream.Seek($Offset, 'Begin') | Out-Null
        $read = $stream.Read($buffer, 0, $Length)
        if ($read -ne $Length) { throw "short read at $Offset ($read of $Length bytes)" }
        return $buffer
    } finally {
        $stream.Dispose()
    }
}

function Get-Le32 {
    param([byte[]]$Bytes, [int]$Offset)
    return [uint32]($Bytes[$Offset] -bor ($Bytes[$Offset + 1] -shl 8) -bor
                     ($Bytes[$Offset + 2] -shl 16) -bor ($Bytes[$Offset + 3] -shl 24))
}

function Get-Sha256 {
    param([byte[]]$Bytes)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try { return ([BitConverter]::ToString($sha.ComputeHash($Bytes))).Replace('-', '').ToLowerInvariant() }
    finally { $sha.Dispose() }
}

$disk = Get-Disk -Number $DiskNumber
if ($disk.IsBoot -or $disk.IsSystem) { throw "disk $DiskNumber is the boot or system disk" }
if ($disk.BusType -ne 'USB') { throw "disk $DiskNumber is $($disk.BusType), not USB" }

$path = "\\.\PhysicalDrive$DiskNumber"
$mbr = Read-RawBytes -Path $path -Offset 0 -Length $Sector
if ($mbr[510] -ne 0x55 -or $mbr[511] -ne 0xAA) { throw "disk $DiskNumber has no MBR signature" }

$firmware = $null
$data = $null
for ($i = 0; $i -lt 4; $i++) {
    $at = 446 + $i * 16
    $type = $mbr[$at + 4]
    $start = Get-Le32 $mbr ($at + 8)
    $count = Get-Le32 $mbr ($at + 12)
    if ($start -eq 0 -or $count -eq 0) { continue }
    if ($type -eq 0) { $firmware = [pscustomobject]@{ Start = $start; Count = $count } }
    if ($type -eq 0x0B -or $type -eq 0x0C) {
        $data = [pscustomobject]@{ Start = $start; Count = $count; Type = $type }
    }
}
if ($null -eq $firmware) { throw "no type-0 firmware entry on disk $DiskNumber" }
if ($firmware.Start -ne $FirmwareLba) {
    throw "the firmware entry starts at $($firmware.Start), expected $FirmwareLba"
}
if ($null -eq $data) { throw "no FAT32 data partition on disk $DiskNumber" }
if ($data.Start -lt ($firmware.Start + $firmware.Count)) {
    throw "the data partition overlaps the firmware range"
}

$boot = Read-RawBytes -Path $path -Offset ([long]$data.Start * $Sector) -Length $Sector
$fatLabel = [Text.Encoding]::ASCII.GetString($boot, 82, 8) -replace "`0", '' -replace ' +$', ''
if ($boot[510] -ne 0x55 -or $boot[511] -ne 0xAA -or $fatLabel -notlike 'FAT*') {
    throw "the data partition does not start with a FAT volume boot sector"
}

$before = [ordered]@{
    Disk = $DiskNumber
    Model = $disk.FriendlyName
    Serial = $disk.SerialNumber
    Bytes = $disk.Size
    FirmwareStart = $firmware.Start
    FirmwareSectors = $firmware.Count
    DataStart = $data.Start
    DataSectors = $data.Count
    DataType = ('0x{0:X2}' -f $data.Type)
    Label = $fatLabel
    FirmwareSha256 = $null
}

if ($FirmwareFile) {
    if (-not (Test-Path -LiteralPath $FirmwareFile)) { throw "no firmware file: $FirmwareFile" }
    $fw = [System.IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $FirmwareFile))
    $got = Read-RawBytes -Path $path -Offset ([long]$FirmwareLba * $Sector) -Length $fw.Length
    $before.FirmwareSha256 = Get-Sha256 $fw
    if ((Get-Sha256 $got) -ne $before.FirmwareSha256) {
        throw "the bytes at sector 63 do not match $FirmwareFile"
    }
}

if (-not $Format) {
    [pscustomobject]$before
    return
}

$volumeBytes = [long]$data.Count * $Sector
if ($volumeBytes -gt 32GB) {
    $size = '{0:N0}' -f ($volumeBytes / 1GB)
    throw ("the data volume is $size GB; Windows' built-in FAT32 formatter stops at 32 GB. " +
           "Use iTunes/Apple Devices restore or a large-FAT32 tool for this size")
}
$partition = Get-Partition -DiskNumber $DiskNumber | Where-Object { $_.Offset -eq ([long]$data.Start * $Sector) }
if ($null -eq $partition) { throw "Windows does not expose the FAT32 partition at offset $($data.Start)" }

if (-not $PSCmdlet.ShouldProcess("disk $DiskNumber partition $($partition.PartitionNumber)",
        "Format the existing FAT32 volume as $Label")) {
    return
}

Format-Volume -Partition $partition -FileSystem FAT32 -NewFileSystemLabel $Label `
    -Confirm:$false -Force | Out-Null

$afterMbr = Read-RawBytes -Path $path -Offset 0 -Length $Sector
if ((Get-Le32 $afterMbr (446 + 8)) -ne $FirmwareLba) {
    throw "the MBR changed during the format; the firmware entry is no longer at sector 63"
}
if ($FirmwareFile) {
    $got = Read-RawBytes -Path $path -Offset ([long]$FirmwareLba * $Sector) -Length $fw.Length
    if ((Get-Sha256 $got) -ne $before.FirmwareSha256) {
        throw "the firmware bytes changed during the format"
    }
}

$after = [ordered]@{}
foreach ($key in $before.Keys) { $after[$key] = $before[$key] }
$after.Format = 'ok'
[pscustomobject]$after
