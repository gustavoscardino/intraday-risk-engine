# Builds the press release from the PCS template, using Microsoft Word (COM).
#
#   powershell -ExecutionPolicy Bypass -File press_release\tools\build_press_release.ps1
#
# Reads  press_release\Press_Release_PCS3860_QUADRIMESTRAL_2026_Grupo_CXX.docx (official template)
#        press_release\tools\press_release_content.json                     (the text, UTF-8)
#        latex\media\<figure>.pdf                                           (thesis figure)
# Writes press_release\Press_Release_PCS3860_QUADRIMESTRAL_2026_Grupo_C17.docx
#        press_release\build\Press_Release_C17.pdf                           (preview)
#
# The text lives in the JSON file so that this script stays ASCII (Windows PowerShell 5.1
# reads scripts without a BOM as ANSI and would corrupt accented characters).

$ErrorActionPreference = "Stop"
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$pr = Join-Path $root "press_release"
$template = Join-Path $pr "Press_Release_PCS3860_QUADRIMESTRAL_2026_Grupo_CXX.docx"
$out = Join-Path $pr "Press_Release_PCS3860_QUADRIMESTRAL_2026_Grupo_C17.docx"
$build = Join-Path $pr "build"
New-Item -ItemType Directory -Force $build | Out-Null
$pdf = Join-Path $build "Press_Release_C17.pdf"

$c = Get-Content -Raw -Encoding UTF8 (Join-Path $PSScriptRoot "press_release_content.json") | ConvertFrom-Json

# Figure: rasterize the thesis PDF with MiKTeX's pdftoppm (same as the banner build)
$png = Join-Path $build ($c.figure + ".png")
if (-not (Test-Path $png)) {
    $pdftoppm = Join-Path $env:LOCALAPPDATA "Programs\MiKTeX\miktex\bin\x64\miktex-pdftoppm.exe"
    & $pdftoppm -r 450 -png -singlefile (Join-Path $root ("latex\media\" + $c.figure + ".pdf")) (Join-Path $build $c.figure)
}

Copy-Item $template $out -Force
$cm = 28.3465
$word = New-Object -ComObject Word.Application
$word.Visible = $false
$word.DisplayAlerts = 0                 # never block on a hidden dialog
try {
    Write-Host "opening $out"
    $doc = $word.Documents.Open($out, $false, $false, $false)
    Write-Host "opened"
    function Find-Box([string]$needle) {
        foreach ($s in $doc.Shapes) {
            try { if ($s.TextFrame.HasText -and $s.TextFrame.TextRange.Text -like "*$needle*") { return $s } } catch {}
        }
        throw "text box with '$needle' not found"
    }

    # Theme
    $theme = Find-Box "Digite o tema"
    $theme.TextFrame.TextRange.Text = $c.theme
    $theme.TextFrame.TextRange.Font.Bold = $true

    Write-Host "theme set"
    # Content: lead, paragraphs, figure and caption, in one text box
    $box = Find-Box "Insira o conte"
    $parts = @($c.lead)
    for ($i = 0; $i -lt $c.paragraphs.Count; $i++) {
        $parts += $c.paragraphs[$i]
        if ($i + 1 -eq $c.figure_after_paragraph) { $parts += "[[FIGURE]]"; $parts += $c.caption }
    }
    $range = $box.TextFrame.TextRange
    $range.Text = ($parts -join "`r")
    $range = $box.TextFrame.TextRange
    $range.Font.Italic = $false
    $range.Font.Size = 10
    $range.ParagraphFormat.SpaceAfter = 6
    $range.ParagraphFormat.Alignment = 3          # justify
    $range.Paragraphs.Item(1).Range.Font.Italic = $true
    foreach ($p in $range.Paragraphs) {
        $t = $p.Range.Text.Trim()
        if ($t -eq "[[FIGURE]]") {
            $p.Alignment = 1
            $p.SpaceAfter = 2
            $r = $p.Range
            $r.MoveEnd(1, -1) | Out-Null
            $r.Text = ""
            $pic = $doc.InlineShapes.AddPicture($png, $false, $true, $r)
            $pic.LockAspectRatio = -1
            $pic.Width = $c.figure_width_cm * $cm
            $pic.AlternativeText = $c.caption
        }
        elseif ($t -eq $c.caption.Trim()) {
            $p.Alignment = 1
            $p.Range.Font.Italic = $true
            $p.Range.Font.Size = 9
        }
    }

    Write-Host "content set"
    # Members and advisor (the co-advisor line is removed)
    $members = Find-Box "Integrantes"
    $members.Width = 19.3 * $cm
    $members.TextFrame.TextRange.Text = "Integrantes: " + $c.members
    $advisor = Find-Box "Orientador"
    $advisor.Width = 14.3 * $cm
    $advisor.TextFrame.TextRange.Text = "Professor(a) Orientador(a): " + $c.advisor
    $advisor.TextFrame.TextRange.ParagraphFormat.Alignment = 0   # left, like the members line

    Write-Host "names set"
    $overflow = $box.TextFrame.Overflowing
    $doc.Save()
    Write-Host "saved"
    $pages = $doc.ComputeStatistics(2)
    $words = $box.TextFrame.TextRange.ComputeStatistics(0)
    # ExportAsFixedFormat hangs on this machine; SaveAs with wdFormatPDF (17) does not.
    # After it, $doc points at the PDF, so close it without saving.
    [object]$pdfPath = [string]$pdf
    [object]$pdfFormat = 17
    $doc.SaveAs([ref]$pdfPath, [ref]$pdfFormat)
    $doc.Close([ref]0)
    $doc = $null
    "content words: $words; pages: $pages; content box overflowing: $overflow"
    "wrote $out"
    "preview $pdf"
}
finally {
    if ($doc) { try { $doc.Close([ref]0) } catch {} }
    $word.Quit([ref]0)
    [void][System.Runtime.InteropServices.Marshal]::ReleaseComObject($word)
}
