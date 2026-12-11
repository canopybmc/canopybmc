{
  writeShellApplication,
  coreutils,
  curl,
  gawk
}:
writeShellApplication {
  name = "github-ssh-keys";
  runtimeInputs = [ coreutils curl gawk ];
  text = builtins.readFile ./github-ssh-keys.sh;
}
