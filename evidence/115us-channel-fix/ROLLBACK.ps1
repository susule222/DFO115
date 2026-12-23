# Restore all root files from evidence\115us-channel-fix\baseline
Copy-Item 'evidence\115us-channel-fix\baseline\native_service.cpp' 'src\native_service.cpp' -Force
Copy-Item 'evidence\115us-channel-fix\baseline\native_login_wire.hpp' 'src\native_login_wire.hpp' -Force
Copy-Item 'evidence\115us-channel-fix\baseline\native_session.hpp' 'src\native_session.hpp' -Force
Copy-Item 'evidence\115us-channel-fix\baseline\ngs_stub115.cpp' 'src\ngs_stub115.cpp' -Force
Copy-Item 'evidence\115us-channel-fix\baseline\RuntimeService.cs' 'launcher\Services\RuntimeService.cs' -Force
Write-Output 'Restored baseline files; rebuild dfo115_native_service and dfo115_ngs_stub to revert binaries.'
