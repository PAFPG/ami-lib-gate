@{
    Common = @(
        'assigns.ini'
        'LICENSE'
        'README.md'
        'logo.jpg'
        'docs\USAGE.md'
        'docs\THIRD-PARTY-NOTICES.md'
        'docs\SUPPORTED-FORMATS.md'
    )
    Directories = @(
        'amiga/c'
        'amiga/l'
        'amiga/s'
        'amiga/T'
        'amiga/libs/xad'
        'amiga/libs/xfd'
        'amiga/libs/compressors'
        'amiga_020/libs/xad'
        'amiga_020/libs/compressors'
    )
    Packages = @(
        @{
            Name = 'ami-lib-gate-{build_number}.zip'
            Files = @('{common}', 'ami-lib-gate.exe')
        }
        @{
            Name = 'ami-lib-gate-{build_number}-win32.zip'
            Files = @('{common}', 'ami-lib-gate-win32.exe')
        }
        @{
            Name = 'ami-lib-gate-{build_number}-sse42.zip'
            Files = @('{common}', 'ami-lib-gate-sse42.exe')
        }
        @{
            Name = 'ami-lib-gate-{build_number}-avx2.zip'
            Files = @('{common}', 'ami-lib-gate-avx2.exe')
        }
        @{
            Name = 'ami-lib-gate-{build_number}-upx.zip'
            Files = @('{common}', 'ami-lib-gate-upx.exe')
            Upx = $true
        }
        @{
            Name = 'ami-lib-gate-{build_number}-win32-upx.zip'
            Files = @('{common}', 'ami-lib-gate-win32-upx.exe')
            Upx = $true
        }
        @{
            Name = 'ami-lib-gate-{build_number}-sse42-upx.zip'
            Files = @('{common}', 'ami-lib-gate-sse42-upx.exe')
            Upx = $true
        }
        @{
            Name = 'ami-lib-gate-{build_number}-avx2-upx.zip'
            Files = @('{common}', 'ami-lib-gate-avx2-upx.exe')
            Upx = $true
        }
    )
}
