# SPDX-License-Identifier: MIT
# Optional PkgTool worker for tools/orbis_package.py in a private Linux mount namespace.
# Stop by creating <BridgeDirectory>/stop. Only Windows-visible package staging paths are accepted.
param(
    [string]$WorkspaceRoot=(Split-Path -Parent $PSScriptRoot),
    [string]$BridgeDirectory=''
)
$ErrorActionPreference='Stop'
$WorkspaceRoot=(Resolve-Path -LiteralPath $WorkspaceRoot).Path
$bridgeRoot=if($BridgeDirectory){[IO.Path]::GetFullPath($BridgeDirectory)}else{Join-Path $WorkspaceRoot 'build\pkg-bridge'}
$stagePrefix=Join-Path $WorkspaceRoot 'build\pkg-stage-'
if(!$bridgeRoot.StartsWith((Join-Path $WorkspaceRoot 'build\'),[StringComparison]::OrdinalIgnoreCase)){throw 'Bridge must be inside the workspace build directory'}
New-Item -ItemType Directory -Force -Path $bridgeRoot | Out-Null
$env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1'
$env:DOTNET_CLI_HOME=Join-Path $bridgeRoot 'dotnet-home'
Write-Output 'Windows package bridge ready'
while(!(Test-Path -LiteralPath (Join-Path $bridgeRoot 'stop'))) {
    foreach($file in Get-ChildItem -LiteralPath $bridgeRoot -Filter '*.request.json') {
        $response=$file.FullName.Replace('.request.json','.result.json')
        if(Test-Path -LiteralPath $response){continue}
        $request=Get-Content -LiteralPath $file.FullName -Raw | ConvertFrom-Json
        if($request.verb -notin @('pkg_build','pkg_validate')){throw 'Unexpected bridge verb'}
        if([IO.Path]::GetFileName($request.tool) -ne 'PkgTool.Core.dll'){throw 'Unexpected package tool'}
        foreach($path in @($request.tool,$request.cwd)+@($request.args)) {
            $absolute=[IO.Path]::GetFullPath($path)
            if(!$absolute.StartsWith($stagePrefix,[StringComparison]::OrdinalIgnoreCase)){throw 'Package path outside staging'}
        }
        $log=$file.FullName.Replace('.request.json','.log')
        $status=1
        Push-Location -LiteralPath $request.cwd
        try {
            $arguments=@('--roll-forward','Major',$request.tool,$request.verb)+@($request.args)
            & 'C:\Program Files\dotnet\dotnet.exe' @arguments *> $log
            $status=$LASTEXITCODE
        } catch {$_ | Out-File -LiteralPath $log -Append}
        finally {Pop-Location}
        @{exit_code=$status;verb=$request.verb} | ConvertTo-Json | Set-Content -LiteralPath ($response+'.tmp') -Encoding utf8
        Move-Item -LiteralPath ($response+'.tmp') -Destination $response
        Write-Output ($request.verb+' exit='+$status+' log='+$log)
    }
    Start-Sleep -Milliseconds 200
}
