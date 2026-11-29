# Builds the press release from the PCS template, using Microsoft Word (COM), following the
# structure of the course examples (C06, C15): theme = thesis title; a bold headline and a dateline;
# a lead paragraph (who, what, main result), then context, approach, results and conclusion with the
# advisor; a captioned figure; members and advisor side by side at the bottom.
#
#   powershell -ExecutionPolicy Bypass -File press_release\tools\build_press_release.ps1
#
# Reads  press_release\Press_Release_PCS3860_QUADRIMESTRAL_2026_Grupo_CXX.docx (official template)
#        press_release\tools\press_release_content.json                     (the text, UTF-8)
#        press_release\build\press_engine_diagram.png  (drawn by build_press_figure.py)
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
python (Join-Path $PSScriptRoot "build_press_figure.py") | Out-Null
if ($LASTEXITCODE -ne 0 -or -not (Test-Path $png)) { throw "Failed to draw the press release figure" }

$cm = 28.3465
$PURPLE = 16711782          # template label colour (#6600FF as a Word BGR value)
$BLACK = 0
$BODY_FONT, $BODY_PT = "Tahoma", 10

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

    # Fit the institutional header above the theme band with a font shared by the body.
    $header = Find-Box "Projeto de Formatura"
    $hr = $header.TextFrame.TextRange
    $hr.Font.Name = $BODY_FONT
    $hr.Paragraphs.Item(1).Range.Font.Size = 14
    $hr.Paragraphs.Item(2).Range.Font.Size = 12
    $hr.Paragraphs.Item(3).Range.Font.Size = 4
    $hr.Paragraphs.Item(4).Range.Font.Size = 11

    # Theme: the thesis title, two centred lines
    $theme = Find-Box "Digite o tema"
    $theme.TextFrame.TextRange.Text = ($c.theme_lines -join "`r")
    $tr = $theme.TextFrame.TextRange
    $tr.Font.Name = $BODY_FONT; $tr.Font.Size = 12; $tr.Font.Bold = $true; $tr.Font.Color = $PURPLE
    $tr.ParagraphFormat.Alignment = 1
    $theme.Height = 1.3 * $cm
    $theme.Top -= 4

    # Body: headline, dateline, paragraphs, figure and caption
    $box = Find-Box "Insira o conte"
    $parts = @($c.headline, $c.dateline)
    for ($i = 0; $i -lt $c.paragraphs.Count; $i++) {
        $parts += $c.paragraphs[$i]
        if ($i + 1 -eq $c.figure_after_paragraph) { $parts += "[[FIGURE]]"; $parts += $c.caption }
    }
    $box.TextFrame.TextRange.Text = $parts -join "`r"
    $range = $box.TextFrame.TextRange
    $range.Font.Name = $BODY_FONT; $range.Font.Size = $BODY_PT
    $range.Font.Italic = $false; $range.Font.Bold = $false; $range.Font.Color = $BLACK
    $range.ParagraphFormat.Alignment = 3                     # justify
    $range.ParagraphFormat.SpaceBefore = 0
    $range.ParagraphFormat.SpaceAfter = 4
    $range.ParagraphFormat.FirstLineIndent = 1.0 * $cm      # indented paragraphs, as in C06 and C15

    $paras = $range.Paragraphs
    $head = $paras.Item(1)                                   # headline
    $head.Range.Font.Bold = $true; $head.Range.Font.Size = 12
    $head.Alignment = 0; $head.FirstLineIndent = 0; $head.SpaceAfter = 2
    $date = $paras.Item(2)                                   # dateline
    $date.Range.Font.Italic = $true
    $date.Alignment = 0; $date.FirstLineIndent = 0; $date.SpaceAfter = 8

    foreach ($p in $range.Paragraphs) {
        $t = $p.Range.Text.Trim()
        if ($t -eq "[[FIGURE]]") {
            $p.Alignment = 1; $p.FirstLineIndent = 0; $p.SpaceBefore = 4; $p.SpaceAfter = 2
            $r = $p.Range
            $r.MoveEnd(1, -1) | Out-Null
            $r.Text = ""
            $pic = $doc.InlineShapes.AddPicture($png, $false, $true, $r)
            $pic.LockAspectRatio = -1
            $pic.Width = $c.figure_width_cm * $cm
            $pic.AlternativeText = $c.figure_alt
        }
        elseif ($t -eq $c.caption.Trim()) {
            $p.Alignment = 1; $p.FirstLineIndent = 0; $p.SpaceAfter = 8
            $p.Range.Font.Size = 9
        }
    }

    # Footer, side by side: members stacked on the left, advisor on the right (no co-advisor line)
    $members = Find-Box "Integrantes"
    $advisor = Find-Box "Orientador"
    $label = "Integrantes:"
    $members.TextFrame.TextRange.Text = $label + "`t" + (@($c.members) -join ([string][char]11 + "`t"))
    $mr = $members.TextFrame.TextRange
    $mr.Font.Name = $BODY_FONT; $mr.Font.Size = $BODY_PT; $mr.Font.Color = $BLACK
    $mr.ParagraphFormat.Alignment = 0
    $mr.ParagraphFormat.FirstLineIndent = 0
    $mr.ParagraphFormat.LeftIndent = 0
    $mr.ParagraphFormat.TabStops.ClearAll()
    $mr.ParagraphFormat.TabStops.Add(2.3 * $cm) | Out-Null
    $lr = $mr.Duplicate; $lr.MoveEnd(1, - ($mr.Text.Length - $label.Length)) | Out-Null
    $lr.Font.Color = $PURPLE
    $members.Width = 9.5 * $cm
    $members.Height = 1.5 * $cm

    $alabel = "Professor(a) Orientador(a):"
    $advisor.TextFrame.TextRange.Text = $alabel + " " + $c.advisor
    $ar = $advisor.TextFrame.TextRange
    $ar.Font.Name = $BODY_FONT; $ar.Font.Size = $BODY_PT; $ar.Font.Color = $BLACK
    $ar.ParagraphFormat.Alignment = 0
    $al = $ar.Duplicate; $al.MoveEnd(1, - ($ar.Text.Length - $alabel.Length)) | Out-Null
    $al.Font.Color = $PURPLE
    $advisor.Width = 9.5 * $cm
    $advisor.Height = 0.6 * $cm
    # The two template boxes are anchored differently; measure both from the page (1 = page)
    foreach ($s in @($members, $advisor)) { $s.RelativeVerticalPosition = 1; $s.RelativeHorizontalPosition = 1 }
    $advisor.Top = $members.Top
    $advisor.Left = $members.Left + 10.0 * $cm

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
