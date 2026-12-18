<#
.SYNOPSIS
    Registers Viewr as the default app for image files and adds "Open with
    Viewr" to the Explorer context menu for every image.

.DESCRIPTION
    Per-user registration (HKCU), so no admin rights are needed. Safe to re-run.

    What it does:
      1. Registers a "Viewr.Image" ProgID pointing at Viewr.exe.
      2. Associates the image extensions below with that ProgID.
      3. Registers Viewr in Settings > Default apps (RegisteredApplications).
      4. Adds "Open with Viewr" to the right-click menu of all images, via
         the "image" perceived type.
      5. Deletes the protected UserChoice keys so the new association takes
         effect. Windows may still show a one-time "How do you want to open
         this file?" prompt: pick Viewr and check "Always".
      6. Adds a Start Menu shortcut and an App Paths entry, so Start search
         and Win+R find "viewr".

.PARAMETER ExePath
    Path to Viewr.exe. Defaults to Viewr.exe next to this script, then
    ..\build\Viewr.exe.

.PARAMETER Extensions
    The extensions Viewr becomes the default for. Defaults to the common
    photo formats and every RAW format Viewr reads.

.PARAMETER Unregister
    Removes everything this script added.

.EXAMPLE
    .\register-viewr.ps1
    .\register-viewr.ps1 -ExePath "C:\Tools\Viewr\Viewr.exe"
    .\register-viewr.ps1 -Extensions .jpg,.jpeg,.png
    .\register-viewr.ps1 -Unregister
#>
[CmdletBinding()]
param(
    [string]$ExePath,
    [string[]]$Extensions,
    [switch]$Unregister
)

$ErrorActionPreference = 'Stop'

$ProgId  = 'Viewr.Image'
$AppName = 'Viewr'
$Classes = 'HKCU:\Software\Classes'

$Standard = @('.jpg', '.jpeg', '.jpe', '.jfif', '.png', '.gif', '.bmp', '.dib', '.tif', '.tiff',
              '.webp', '.heic', '.heif', '.avif', '.jxr', '.wdp', '.ico', '.jxl')
$Raw = @('.3fr', '.ari', '.arw', '.bay', '.cap', '.cr2', '.cr3', '.crw', '.dcr', '.dcs', '.dng',
         '.drf', '.eip', '.erf', '.fff', '.iiq', '.k25', '.kdc', '.mdc', '.mef', '.mos', '.mrw',
         '.nef', '.nrw', '.orf', '.pef', '.ptx', '.pxn', '.r3d', '.raf', '.raw', '.rw2', '.rwl',
         '.rwz', '.sr2', '.srf', '.srw', '.x3f')
if (-not $Extensions) { $Extensions = $Standard + $Raw }

if (-not $Unregister) {
    if (-not $ExePath) {
        foreach ($candidate in @((Join-Path $PSScriptRoot 'Viewr.exe'),
                                 (Join-Path $PSScriptRoot '..\build\Viewr.exe'))) {
            if (Test-Path $candidate) { $ExePath = $candidate; break }
        }
    }
    if (-not $ExePath -or -not (Test-Path $ExePath)) {
        throw "Viewr.exe not found. Place this script next to Viewr.exe or pass -ExePath."
    }
    $ExePath = (Resolve-Path $ExePath).Path
}

function Set-RegDefault([string]$Path, [string]$Value) {
    if (-not (Test-Path $Path)) { New-Item -Path $Path -Force | Out-Null }
    Set-ItemProperty -Path $Path -Name '(Default)' -Value $Value
}

function Remove-RegKey([string]$Path) {
    if (Test-Path $Path) { Remove-Item -Path $Path -Recurse -Force }
}

# Windows protects the UserChoice key with a deny-write ACL and a hash, but the
# key itself can be deleted; Windows then falls back to the HKCU association.
function Remove-UserChoice([string]$Extension) {
    $key = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\$Extension\UserChoice"
    if (Test-Path $key) {
        try {
            Remove-Item -Path $key -Force
        } catch {
            Write-Warning "Could not clear the existing default for $Extension. Windows may prompt on first open: choose Viewr and check 'Always'."
        }
    }
}

# Tells Explorer that file associations changed, so icons and menus refresh.
function Update-Explorer {
    $signature = @'
[System.Runtime.InteropServices.DllImport("shell32.dll")]
public static extern void SHChangeNotify(int wEventId, int uFlags, System.IntPtr dwItem1, System.IntPtr dwItem2);
'@
    $shell = Add-Type -MemberDefinition $signature -Name 'Shell32Notify' -Namespace 'Viewr' -PassThru
    $shell::SHChangeNotify(0x08000000, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero) # SHCNE_ASSOCCHANGED
}

$shortcutPath = Join-Path ([Environment]::GetFolderPath('Programs')) 'Viewr.lnk'
$appPaths = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\App Paths\Viewr.exe'
$menu = "$Classes\SystemFileAssociations\image\shell\Viewr.Open"

# ---------------------------------------------------------------------------
# Unregister
# ---------------------------------------------------------------------------
if ($Unregister) {
    Write-Host "Unregistering $AppName..."
    Remove-RegKey "$Classes\$ProgId"
    Remove-RegKey "$Classes\Applications\Viewr.exe"
    Remove-RegKey "HKCU:\Software\$AppName\Capabilities"
    $regApps = 'HKCU:\Software\RegisteredApplications'
    if (Test-Path $regApps) {
        Remove-ItemProperty -Path $regApps -Name $AppName -ErrorAction SilentlyContinue
    }
    if (Test-Path $shortcutPath) { Remove-Item $shortcutPath -Force }
    Remove-RegKey $appPaths
    Remove-RegKey $menu

    foreach ($ext in ($Standard + $Raw)) {
        # Only clear the extension's default if it still points at our ProgID.
        $extKey = "$Classes\$ext"
        if (Test-Path $extKey) {
            $current = (Get-ItemProperty -Path $extKey -ErrorAction SilentlyContinue).'(Default)'
            if ($current -eq $ProgId) {
                Remove-ItemProperty -Path $extKey -Name '(Default)' -ErrorAction SilentlyContinue
                Remove-UserChoice $ext
            }
            $openWith = "$extKey\OpenWithProgids"
            if (Test-Path $openWith) {
                Remove-ItemProperty -Path $openWith -Name $ProgId -ErrorAction SilentlyContinue
            }
        }
    }
    Update-Explorer
    Write-Host "Done. $AppName has been unregistered."
    return
}

# ---------------------------------------------------------------------------
# Register
# ---------------------------------------------------------------------------
Write-Host "Registering $AppName from: $ExePath"
$openCommand = "`"$ExePath`" `"%1`""

# 1. ProgID: what the file types point at.
Set-RegDefault "$Classes\$ProgId"                    "$AppName Image"
Set-RegDefault "$Classes\$ProgId\DefaultIcon"        '%1' # let the thumbnail handler draw it
Set-RegDefault "$Classes\$ProgId\shell"              'open'
Set-RegDefault "$Classes\$ProgId\shell\open"         "Open with $AppName"
Set-RegDefault "$Classes\$ProgId\shell\open\command" $openCommand

# 2. Application entry: makes Viewr appear in the "Open with" picker.
Set-RegDefault "$Classes\Applications\Viewr.exe\shell\open\command" $openCommand
Set-ItemProperty -Path "$Classes\Applications\Viewr.exe" -Name 'FriendlyAppName' -Value $AppName

# 3. Capabilities: makes Viewr appear in Settings > Default apps.
$caps = "HKCU:\Software\$AppName\Capabilities"
if (-not (Test-Path "$caps\FileAssociations")) { New-Item -Path "$caps\FileAssociations" -Force | Out-Null }
Set-ItemProperty -Path $caps -Name 'ApplicationName'        -Value $AppName
Set-ItemProperty -Path $caps -Name 'ApplicationDescription' -Value 'Fast image viewer'
foreach ($ext in $Extensions) {
    Set-ItemProperty -Path "$caps\FileAssociations" -Name $ext -Value $ProgId
}
$regApps = 'HKCU:\Software\RegisteredApplications'
if (-not (Test-Path $regApps)) { New-Item -Path $regApps -Force | Out-Null }
Set-ItemProperty -Path $regApps -Name $AppName -Value "Software\$AppName\Capabilities"

# 4. Default-app association.
foreach ($ext in $Extensions) {
    Set-RegDefault "$Classes\$ext" $ProgId
    $openWith = "$Classes\$ext\OpenWithProgids"
    if (-not (Test-Path $openWith)) { New-Item -Path $openWith -Force | Out-Null }
    Set-ItemProperty -Path $openWith -Name $ProgId -Value ([byte[]]@()) -Type None
    Remove-UserChoice $ext
}

# 5. "Open with Viewr" on every image, whatever its default app.
Set-RegDefault $menu "Open with $AppName"
Set-ItemProperty -Path $menu -Name 'Icon' -Value "`"$ExePath`",0"
Set-RegDefault "$menu\command" $openCommand

# 6. Start Menu shortcut and App Paths.
$wsh = New-Object -ComObject WScript.Shell
$link = $wsh.CreateShortcut($shortcutPath)
$link.TargetPath = $ExePath
$link.WorkingDirectory = (Split-Path $ExePath -Parent)
$link.IconLocation = "$ExePath,0"
$link.Description = 'Viewr - fast image viewer'
$link.Save()
Set-RegDefault $appPaths $ExePath
Set-ItemProperty -Path $appPaths -Name 'Path' -Value (Split-Path $ExePath -Parent)

Update-Explorer

Write-Host ''
Write-Host "Done. $AppName is the default for $($Extensions.Count) extensions."
Write-Host 'If Windows asks "How do you want to open this file?" the first time,'
Write-Host 'pick Viewr and check "Always". After that it sticks.'
