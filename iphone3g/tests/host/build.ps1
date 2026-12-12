<#
.SYNOPSIS
  Builds and runs the host tests for the networking core (BearSSL + App/Core) with the
  local clang (LLVM 19, mingw target). Outputs go to tests/host/out/ (git-ignored).

.PARAMETER Variant
  64  (default) BearSSL autodetected for this PC (64-bit, int128).
  32  Forces BearSSL's portable 32-bit code paths (-DBR_64=0 -DBR_INT128=0 -DBR_AES_X86NI=0
      -DBR_SSE2=0). This is what the iPhone 3G (armv6, ILP32) will run, so the same tests are
      repeated on it.

.PARAMETER BuildOnly
  Compile and link, do not run the tests.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tests\host\build.ps1
  powershell -ExecutionPolicy Bypass -File tests\host\build.ps1 -Variant 32

.PARAMETER ApiKeyFile
  File with the PodTube access key (one line). Enables the live HLS checks against the
  server (play, master, audio playlist, two segments). Defaults to $env:PODTUBE_API_KEY_FILE.
  The test program reads the file itself; the key is never printed, copied or stored here.
  Without a key file those checks are reported as SKIP.

.NOTES
  Exit code: the number of failed checks from net_test (0 = all passed or skipped), or
  a non-zero compiler exit code if the build failed.
#>
[CmdletBinding()]
param(
    [ValidateSet('64', '32')]
    [string]$Variant = '64',
    [switch]$BuildOnly,
    [string]$ApiKeyFile = ''
)

$ErrorActionPreference = 'Stop'

$here = $PSScriptRoot
$repo = Split-Path -Parent (Split-Path -Parent $here)
$bear = Join-Path $repo 'ThirdParty\bearssl'
$core = Join-Path $repo 'App\Core'
$out = Join-Path $here 'out'
$obj = Join-Path $out ("obj" + $Variant)
$exe = Join-Path $out ("net_test_" + $Variant + ".exe")
$log = Join-Path $out ("net_test_" + $Variant + ".log")

$clang = (Get-Command clang -ErrorAction Stop).Source
Write-Host ("clang: " + $clang)
Write-Host ((& $clang --version | Select-Object -First 1))

New-Item -ItemType Directory -Force -Path $obj | Out-Null

$variantDefs = @()
if ($Variant -eq '32') {
    $variantDefs = @('-DBR_64=0', '-DBR_INT128=0', '-DBR_AES_X86NI=0', '-DBR_SSE2=0')
}
$bearInc = @('-I', (Join-Path $bear 'inc'), '-I', (Join-Path $bear 'src'))
$coreInc = @('-I', (Join-Path $bear 'inc'), '-I', $core)

function Invoke-Clang {
    param([string[]]$Arguments, [string]$What)
    & $clang @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw ("clang failed while building " + $What + " (exit " + $LASTEXITCODE + ")")
    }
}

# 1. BearSSL: one object per source file, rebuilt only when the source is newer.
#    Compiled with -w: warnings are BearSSL's, not ours. Our code is checked below.
$bearSrcRoot = Join-Path $bear 'src'
$bearObjs = @()
$bearCount = 0
foreach ($src in (Get-ChildItem -Path $bearSrcRoot -Recurse -File -Filter '*.c')) {
    $rel = $src.FullName.Substring($bearSrcRoot.Length + 1) -replace '[\\/]', '_'
    $o = Join-Path $obj ('bearssl_' + [IO.Path]::GetFileNameWithoutExtension($rel) + '.o')
    $bearObjs += $o
    if ((Test-Path $o) -and ((Get-Item $o).LastWriteTime -ge $src.LastWriteTime)) {
        continue
    }
    $bearCount++
    Invoke-Clang -What ('BearSSL ' + $src.Name) -Arguments (@('-c', '-std=c99', '-O2', '-w') + $variantDefs + $bearInc + @($src.FullName, '-o', $o))
}
Write-Host ("BearSSL: " + $bearObjs.Count + " objects (" + $bearCount + " rebuilt)")

# 2. App/Core and the test programs, with our warning flags.
$coreSrcs = @(
    (Join-Path $core 'pt_sock.c'),
    (Join-Path $core 'pt_thread.c'),
    (Join-Path $core 'pt_tls.c'),
    (Join-Path $core 'pt_http.c'),
    (Join-Path $core 'pt_json.c'),
    (Join-Path $core 'pt_hls.c'),
    (Join-Path $core 'pt_yt.c'),
    (Join-Path $core 'pt_sig.c'),
    (Join-Path $core 'pt_proxy.c'),
    (Join-Path $core 'pt_trust_anchors.c')
)
$testSrcs = @((Join-Path $here 'net_test.c'), (Join-Path $here 'video_test.c'))
$coreObjs = @()
$testObjs = @()
foreach ($src in ($coreSrcs + $testSrcs)) {
    $name = [IO.Path]::GetFileNameWithoutExtension($src)
    $o = Join-Path $obj ($name + '.o')
    if ($coreSrcs -contains $src) { $coreObjs += $o } else { $testObjs += $o }
    Write-Host ("compiling " + $name + ".c")
    Invoke-Clang -What $name -Arguments (@('-c', '-std=c99', '-O2', '-g0', '-Wall', '-Wextra', '-pedantic', '-Werror') + $variantDefs + $coreInc + @($src, '-o', $o))
}

# 3. Link: one program per test file, both with the same core objects.
$vExe = Join-Path $out ("video_test_" + $Variant + ".exe")
$vLog = Join-Path $out ("video_test_" + $Variant + ".log")
Write-Host ("linking " + (Split-Path -Leaf $exe))
Invoke-Clang -What 'net_test.exe' -Arguments (@('-o', $exe, $testObjs[0]) + $coreObjs + $bearObjs + @('-lws2_32', '-ladvapi32'))
Invoke-Clang -What 'video_test.exe' -Arguments (@('-o', $vExe, $testObjs[1]) + $coreObjs + $bearObjs + @('-lws2_32', '-ladvapi32'))
Write-Host ("built " + $exe + " and " + $vExe)

if ($BuildOnly) {
    exit 0
}

# 4. Local TLS servers for the certificate-error checks. They need openssl (shipped with
#    Git for Windows). Without it those two checks are reported as SKIP.
$openssl = $null
$found = Get-Command openssl -ErrorAction SilentlyContinue
if ($found) {
    $openssl = $found.Source
} elseif (Test-Path 'C:\Program Files\Git\usr\bin\openssl.exe') {
    $openssl = 'C:\Program Files\Git\usr\bin\openssl.exe'
}
$servers = @()
$testArgs = @()
$code = 1   # stays 1 unless the test run completes
try {
    if ($openssl) {
        $tls = Join-Path $out 'tls'
        New-Item -ItemType Directory -Force -Path $tls | Out-Null
        $expCert = Join-Path $tls 'expired-cert.pem'
        $expKey = Join-Path $tls 'expired-key.pem'
        $okCert = Join-Path $tls 'selfsigned-cert.pem'
        $okKey = Join-Path $tls 'selfsigned-key.pem'
        # Generated once and kept: the expired one is expired for good, the other lasts 10 years.
        # openssl writes progress to stderr; PowerShell would turn that into an error, so
        # run it with ErrorActionPreference relaxed and check the exit code instead.
        $prev = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try {
            if (-not (Test-Path $expCert)) {
                & $openssl req -x509 -newkey rsa:2048 -nodes -keyout $expKey -out $expCert -subj '/CN=localhost' -not_before 20010101000000Z -not_after 20020101000000Z *> $null
                if ($LASTEXITCODE -ne 0) { throw 'openssl could not create the expired test certificate' }
            }
            if (-not (Test-Path $okCert)) {
                & $openssl req -x509 -newkey rsa:2048 -nodes -keyout $okKey -out $okCert -subj '/CN=localhost' -days 3650 *> $null
                if ($LASTEXITCODE -ne 0) { throw 'openssl could not create the self-signed test certificate' }
            }
        }
        finally {
            $ErrorActionPreference = $prev
        }
        $servers += Start-Process -FilePath $openssl -ArgumentList @('s_server', '-accept', '8443', '-cert', $expCert, '-key', $expKey, '-tls1_2', '-quiet') -PassThru -WindowStyle Hidden
        $servers += Start-Process -FilePath $openssl -ArgumentList @('s_server', '-accept', '8444', '-cert', $okCert, '-key', $okKey, '-tls1_2', '-quiet') -PassThru -WindowStyle Hidden
        Start-Sleep -Seconds 2
        $testArgs = @('--local-tls', '8443', '8444')
    } else {
        Write-Host 'openssl not found: the local certificate tests will be skipped.'
    }

    # The live HLS checks need the access key; the program reads the file itself.
    $keyFile = if ($ApiKeyFile) { $ApiKeyFile } else { $env:PODTUBE_API_KEY_FILE }
    if ($keyFile) {
        if (Test-Path -LiteralPath $keyFile -PathType Leaf) {
            $testArgs += @('--api-key-file', $keyFile)
        } else {
            Write-Host 'The access key file given for the live checks does not exist: they will be skipped.'
        }
    }

    # 5. Run. Output is shown and saved.
    Write-Host ""
    Write-Host ("running net_test (variant " + $Variant + ")")
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    & $exe @testArgs 2>&1 | Tee-Object -FilePath $log
    $code = $LASTEXITCODE
    Write-Host ("exit code: " + $code + " (log: " + $log + ")")

    # The video path: the proxy against a fake upstream (offline), then the live YouTube checks.
    Write-Host ""
    Write-Host ("running video_test (variant " + $Variant + ")")
    # The same key file as net_test: the server's ejs/player and ejs/solve are checked with it (the program reads it).
    $vTestArgs = @()
    if ($keyFile -and (Test-Path -LiteralPath $keyFile -PathType Leaf)) {
        $vTestArgs = @('--api-key-file', $keyFile)
    }
    & $vExe @vTestArgs 2>&1 | Tee-Object -FilePath $vLog
    $vcode = $LASTEXITCODE
    Write-Host ("exit code: " + $vcode + " (log: " + $vLog + ")")
    $ErrorActionPreference = $prev
    $code = [Math]::Min(255, $code + $vcode)
}
finally {
    foreach ($p in $servers) {
        if ($p -and -not $p.HasExited) {
            Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
        }
    }
}
exit $code
