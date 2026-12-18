# Fleck 1.0.2 scans only the Window when generating C++ model bindings.
# Expand this application's declarative views for that scan; runtime resources stay scoped UserControls.
param([Parameter(Mandatory)][string]$Page, [Parameter(Mandatory)][string]$Output)
$ErrorActionPreference = 'Stop'

function Read-Page([string]$Path) {
  $xml = [System.Xml.XmlDocument]::new()
  $xml.XmlResolver = $null
  $xml.Load($Path)
  return ,$xml
}

$document = Read-Page $Page
$views = @{}
foreach ($file in Get-ChildItem -LiteralPath (Split-Path $Page) -Filter '*.fleck') {
  $view = Read-Page $file.FullName
  $root = $view.DocumentElement
  if ($root.LocalName -eq 'UserControl') {
    $views["$($root.GetAttribute('Namespace'))|$($root.GetAttribute('Class'))"] = $root
  }
}

function Expand-Views([System.Xml.XmlElement]$Element, [string[]]$Stack = @()) {
  foreach ($child in @($Element.ChildNodes)) {
    if ($child -isnot [System.Xml.XmlElement]) { continue }
    $key = "$($child.NamespaceURI)|$($child.LocalName)"
    if ($views.ContainsKey($key)) {
      if ($Stack -contains $key) { throw "Recursive Fleck view: $key" }
      $wrapper = $document.CreateElement('Grid', 'urn:sunfleck:v1')
      foreach ($attribute in $child.Attributes) {
        [void]$wrapper.SetAttributeNode($document.ImportNode($attribute, $true))
      }
      foreach ($content in $views[$key].ChildNodes) {
        [void]$wrapper.AppendChild($document.ImportNode($content, $true))
      }
      [void]$Element.ReplaceChild($wrapper, $child)
      Expand-Views $wrapper ($Stack + $key)
    } else {
      Expand-Views $child $Stack
    }
  }
}

Expand-Views $document.DocumentElement
$document.Save($Output)
