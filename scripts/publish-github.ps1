$ErrorActionPreference = 'Stop'
$repoName = if ($env:NEXORA_REPO_NAME) { $env:NEXORA_REPO_NAME } else { 'nexora-linux' }
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

foreach ($tool in @('git', 'gh')) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        throw "Commande manquante : $tool. Installe Git et GitHub CLI avant de continuer."
    }
}

Push-Location $root
try {
    gh auth status --hostname github.com *> $null
    if ($LASTEXITCODE -ne 0) {
        throw 'GitHub CLI non authentifie. Lance d abord : gh auth login'
    }

    git rev-parse --is-inside-work-tree *> $null
    if ($LASTEXITCODE -eq 0) {
        git remote get-url origin *> $null
        if ($LASTEXITCODE -eq 0) {
            throw 'Un remote origin existe deja. Refus de pousser vers une destination inconnue.'
        }
    }
    else {
        git init --initial-branch=main
        if ($LASTEXITCODE -ne 0) { throw 'Echec de git init.' }
    }

    git add -A
    if ($LASTEXITCODE -ne 0) { throw 'Echec de git add.' }

    git diff --cached --quiet
    if ($LASTEXITCODE -eq 1) {
        git -c user.name='NEXORA Linux' -c user.email='nexora@users.noreply.github.com' commit -m 'Initial NEXORA Linux prototype'
        if ($LASTEXITCODE -ne 0) { throw 'Echec du commit initial.' }
    }
    elseif ($LASTEXITCODE -ne 0) {
        throw 'Impossible de verifier les changements Git.'
    }

    gh repo create $repoName --private --source $root --remote origin --push --description 'Arch-based Linux prototype with XFCE, Firefox and Python'
    if ($LASTEXITCODE -ne 0) { throw 'GitHub n a pas pu creer le depot ou pousser le commit.' }

    Write-Host "Depot prive cree et pousse : https://github.com/$(gh api user --jq .login)/$repoName"
}
finally {
    Pop-Location
}
