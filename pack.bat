@echo off
powershell -Command "$folder=(Get-Item .).Name; Compress-Archive -Path * -DestinationPath \"$folder.zip\" -Force"
echo 已生成 %folder%.zip
pause