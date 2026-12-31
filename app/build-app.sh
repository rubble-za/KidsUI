#!/bin/bash
# Builds KidsUI-Wizard.exe in the project folder, one file with the newest KidsUI package inside.
# Run ../build.sh first. Needs: apt install mono-mcs mono-runtime libmono-system-management4.0-cil \
#   libmono-system-windows-forms4.0-cil libmono-system-io-compression4.0-cil python3-pil
# "build-app.sh test" builds the fake-card version for test/test_wizard.py into work/ instead.
set -euo pipefail
cd "$(dirname "$0")"; W=../work; mkdir -p $W; . ../upstream.env
PKG=$(ls ../release/KidsUI-[0-9]*.zip | sort -V | tail -1)
echo "static class BuildInfo { public const string Package = \"$(basename "$PKG" .zip)\", Version = \"$(basename "$PKG" | cut -d- -f2)\"; }" > $W/BuildInfo.cs
python3 make_res.py app.ico app.manifest $W/app.res
if [ "${1:-}" = test ]; then OUT=$W/KidsUI-Wizard-test.exe; DISKS=test/MockDisks.cs; else OUT=../KidsUI-Wizard.exe; DISKS=WindowsDisks.cs; fi
# Compile against the real .NET Framework 4.8 definitions. Mono's own libraries have extra methods that Windows lacks.
R=$W/refasm
if [ ! -d $R/.git ]; then git init -q $R; git -C $R remote add origin https://github.com/mono/reference-assemblies.git; fi
git -C $R cat-file -e $REFASM_COMMIT^{commit} 2>/dev/null || git -C $R fetch -q --depth 1 origin $REFASM_COMMIT
git -C $R checkout -q -f $REFASM_COMMIT; N=$R/v4.8
mcs -langversion:5 -nostdlib -noconfig -target:winexe -platform:anycpu -optimize -win32res:$W/app.res -out:$OUT Wizard.cs Engine.cs CardWriter.cs $DISKS $W/BuildInfo.cs \
  -resource:"$PKG",package.zip -r:$N/mscorlib.dll -r:$N/System.dll -r:$N/System.Core.dll -r:$N/System.Management.dll \
  -r:$N/System.Windows.Forms.dll -r:$N/System.Drawing.dll -r:$N/System.IO.Compression.dll
echo "Built $OUT"
