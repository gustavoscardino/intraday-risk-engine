# Builds the press release from the PCS template, using Microsoft Word (COM), in the format of the
# course example C04: theme = thesis title (Arial 14, centred), body in Times New Roman 12 justified,
# a diagram of the system at the end, members and advisor with the label in the template colour.
#
#   powershell -ExecutionPolicy Bypass -File press_release\tools\build_press_release.ps1
#
# Reads  press_release\Press_Release_PCS3860_QUADRIMESTRAL_2026_Grupo_CXX.docx (official template)
#        press_release\tools\press_release_content.json                     (the text, UTF-8)
#        press_release\build\press_engine_diagram.png  (drawn by build_press_figure.py if missing)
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
$png = Join-Path $build $c.figure_png
if (-not (Test-Path $png)) { python (Join-Path $PSScriptRoot "build_press_figure.py") | Out-Null }

$cm = 28.3465
$PURPLE = 16711782          # template label colour (#6600FF as a Word BGR value)
$BLACK = 0

Copy-Item $template $out -Force
$word = New-Object -ComObject Word.Application
$word.Visible = $false
$word.DisplayAlerts = 0                 # never block on a hidden dialog
$doc = $null
try {
    $doc = $word.Documents.Open($out, $false, $false, $false)
    function Find-Box([string]$needle) {
        foreach ($s in $doc.Shapes) {
            try { if ($s.TextFrame.HasText -and $s.TextFrame.TextRange.Text -like "*$needle*") { return $s } } catch {}
        }
        throw "text box with '$needle' not found"
    }

    # Theme: the thesis title, two centred lines
    $theme = Find-Box "Digite o tema"
    $theme.TextFrame.TextRange.Text = ($c.theme_lines -join "`r")
    $tr = $theme.TextFrame.TextRange
    $tr.Font.Name = "Arial"; $tr.Font.Size = 14; $tr.Font.Bold = $false; $tr.Font.Color = $PURPLE
    $tr.ParagraphFormat.Alignment = 1
    $theme.Height = 1.3 * $cm

    # Body: three paragraphs and the diagram, in the content box
    $box = Find-Box "Insira o conte"
    $box.TextFrame.TextRange.Text = (@($c.paragraphs) + "[[FIGURE]]") -join "`r"
    $range = $box.TextFrame.TextRange
    $range.Font.Name = "Times New Roman"; $range.Font.Size = 12
    $range.Font.Italic = $false; $range.Font.Bold = $false; $range.Font.Color = $BLACK
    $range.ParagraphFormat.Alignment = 3          # justify
    $range.ParagraphFormat.SpaceBefore = 0
    $range.ParagraphFormat.SpaceAfter = 12
    foreach ($p in $range.Paragraphs) {
        if ($p.Range.Text.Trim() -eq "[[FIGURE]]") {
            $p.Alignment = 1
            $p.SpaceAfter = 0
            $r = $p.Range
            $r.MoveEnd(1, -1) | Out-Null
            $r.Text = ""
            $pic = $doc.InlineShapes.AddPicture($png, $false, $true, $r)
            $pic.LockAspectRatio = -1
            $pic.Width = $c.figure_width_cm * $cm
            $pic.AlternativeText = "Diagram of the replay engine: recorded prices, feed checks, four models refitted daily and a 99% VaR every 15 minutes, evaluated on forecast accuracy, computational cost and robustness."
        }
    }

    # Members and advisor: label in the template colour, names in black (no co-advisor line)
    function Set-Labelled($box, [string]$label, [string]$value, [double]$widthCm) {
        $box.Width = $widthCm * $cm
        $box.TextFrame.TextRange.Text = $label + " " + $value
        $r = $box.TextFrame.TextRange
        $r.ParagraphFormat.Alignment = 0
        $r.Font.Color = $PURPLE
        # text boxes are a separate story: offset a copy of the box range, not $doc.Range()
        $names = $r.Duplicate
        $names.MoveStart(1, $label.Length + 1) | Out-Null
        $names.Font.Color = $BLACK
    }
    Set-Labelled (Find-Box "Integrantes") "Integrantes:" $c.members 19.3
    Set-Labelled (Find-Box "Orientador") "Professor(a) Orientador(a):" $c.advisor 14.3

    $overflow = $box.TextFrame.Overflowing
    $doc.Save()
    $pages = $doc.ComputeStatistics(2)
    $words = $box.TextFrame.TextRange.ComputeStatistics(0)
    # ExportAsFixedFormat hangs on this machine; SaveAs with wdFormatPDF (17) does not.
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
