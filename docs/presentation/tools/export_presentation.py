"""Export the PowerPoint slides to PDF and update the website download.

Run with Python 3 and LibreOffice (`soffice` or `libreoffice` on PATH).
"""

import shutil
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory


def main():
    presentation = Path(__file__).resolve().parents[1]
    repo = presentation.parents[1]
    stem = "Apresentacao_PCS3860_QUADRIMESTRAL_2026_Grupo_C17"
    source = presentation / f"{stem}.pptx"
    pdf = source.with_suffix(".pdf")
    site_pdf = repo / "site" / "assets" / "presentation.pdf"
    office = shutil.which("soffice") or shutil.which("libreoffice")
    if office is None:
        raise SystemExit("LibreOffice was not found on PATH.")

    with TemporaryDirectory(prefix="presentation-export-") as tmp:
        output = Path(tmp)
        profile = (output / "profile").as_uri()
        subprocess.run(
            [
                office,
                f"-env:UserInstallation={profile}",
                "--headless",
                "--convert-to",
                'pdf:impress_pdf_Export:{"ExportNotesPages":{"type":"boolean","value":"false"}}',
                "--outdir",
                str(output),
                str(source),
            ],
            check=True,
        )
        exported = output / pdf.name
        if not exported.is_file():
            raise SystemExit(f"LibreOffice did not export {source.name}.")
        with exported.open("rb") as stream:
            if stream.read(5) != b"%PDF-":
                raise SystemExit(f"LibreOffice did not produce a valid PDF for {source.name}.")
        shutil.copyfile(exported, pdf)
        shutil.copyfile(exported, site_pdf)


if __name__ == "__main__":
    main()
