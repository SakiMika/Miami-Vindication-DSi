# Miami Street View cho Nintendo DSi

## Build ROM bằng GitHub Actions

1. Giải nén gói mã nguồn vào một repository GitHub **riêng tư**. Đưa cả thư mục `.github` lên nhánh mặc định và bật Actions.
2. Trên Windows, mở `Open-Builder.cmd` để trình duyệt tới `index.html5`. Trên macOS hoặc Linux, chạy `node tools/serve-builder.cjs --open`. Cần Node.js 22 trở lên. Có thể mở `index.html` để xem giao diện. Trình chạy cục bộ phụ trách gửi ZIP tới GitHub.
3. Chọn ZIP chứa dữ liệu đã giải nén của bạn, nhập `owner/repo` và GitHub token cấp riêng cho repository đó. Token cần **Contents: Read and write** và **Actions: Read and write**. Chọn **Gửi dữ liệu và build**. Trình chạy không lưu token vào đĩa. [Tạo token có quyền theo repository](https://github.com/settings/personal-access-tokens/new)
4. Theo dõi lượt build ngay trên trang hoặc ở tab Actions. Khi thành công, mở artifact **Miami-Street-View-DSi** để tải `Miami-Street-View-DSi.nds` và mã SHA-256. GitHub giữ artifact trong một ngày.

File `Gangstar-Miami-Vindication-Data.zip` với cấu trúc `gameloft/games/Gangstar2/` là đầu vào phù hợp. Cũng có thể ZIP thư mục đã giải nén theo cách khác miễn các file game nằm cùng một thư mục. Trình build dùng một draft release tạm để chuyển ZIP và xóa draft khi workflow kết thúc. Nếu workflow bị hủy trước bước dọn dẹp, draft có tên `Miami DSi input …` trong mục Releases.

## Chơi trên DSi

Mở `Miami-Street-View-DSi.nds` ở chế độ DSi. Nhặt vũ khí lần đầu để trang bị ngay. Chạm icon ở màn hình dưới để lần lượt đổi giữa tay không và các vũ khí đã có. Khi đi bộ, **Y** khóa hoặc hủy khóa mục tiêu, kể cả lúc dùng tay không. **A** đấm, bắn hoặc ném theo vũ khí đang cầm. Chạm **MENU** để tạm dừng, xem điều khiển và xem số tam giác.

Bấm **SELECT** để mở danh mục. **L/R** đổi mẫu, **Y** đổi nhóm, D-pad xoay và **A/B** thu phóng. **X** đưa mẫu được chọn vào bản đồ nếu gần đó có điểm hoặc vùng spawn gốc dành cho mẫu. Với model vũ khí, hãy tới điểm nhặt trên bản đồ. Sau khi trở lại bản đồ, đến gần phương tiện rồi bấm **X** để điều khiển.

Danh mục có 30 mẫu ô tô và biến thể, 5 mẫu mô tô, 6 phương tiện nước, 2 trực thăng, 1 mẫu metro, 43 NPC, cá sấu và 9 vật phẩm vũ khí. Bản port dùng LOD của nguồn khi có, gộp các file chi tiết cao và thấp của cùng mẫu, giữ các biến thể ngoại hình riêng và gộp những NPC trùng giữa file đơn và gói cutscene. Các bản NPC chỉ có trong gói đi bộ được lấy trực tiếp từ gói đó. NPC trong thành phố dùng AI đi bộ, phản ứng và làm tài xế của prototype.

Bản đồ đọc 44 vị trí hộp cứu thương, 16 vị trí vũ khí, 949 marker xe và 96 vùng spawn từ `nitro:/roster/spawns.bin`. Tọa độ vật phẩm và tọa độ mặt bằng, hướng của phương tiện lấy từ `collectibles.gmap` và `sidemission.gmap`. Xe đỗ, thuyền và trực thăng cần bề mặt phù hợp tại marker gốc. Số lượng phương tiện hoạt động quanh người chơi được giới hạn cho DSi. Xe đang lưu thông và NPC dùng danh sách mẫu của từng khu. Cá sấu xuất hiện trong sáu vùng đầm lầy gốc, dùng animation gốc để bơi, bò và cắn. Hai tuyến metro trong `nitro:/roster/rail.bin` dùng cùng hệ tọa độ với bản đồ. Model tải theo nhu cầu từ `nitro:/roster/models.bin`, với cache 16 mẫu và ngân sách tam giác chung cho cả cảnh.

Đi bộ tới cờ hồng trên minimap để nhận **Quick Delivery** ở CP 2. Cờ chuyển tới CP 3 để lấy kiện hàng, rồi tới CP 4 để giao. Đi bộ vào vùng mũi tên tại mỗi điểm để xác nhận. Có 90 giây chơi cho mỗi chặng. Đồng hồ dừng khi mở MENU hoặc trình xem model.

Minimap đánh dấu checkpoint bằng **C** và ghi số điểm hiện dùng dưới bản đồ. Hết giờ hoặc bấm **START** trong nhiệm vụ đưa nhân vật về checkpoint đã kích hoạt và đặt lại đồng hồ của chặng hiện tại. Mất hết máu đưa nhân vật tới bệnh viện Downtown. NitroFS tải khu vực hồi sinh theo cùng bộ tải ô của thành phố.

ROM lưu nhiệm vụ, chặng và checkpoint vào hai tệp luân phiên `miami-campaign-a.dat` và `miami-campaign-b.dat` tại gốc SD. Khi mở lại cùng bản chiến dịch, nhân vật trở lại checkpoint đã lưu. Bản mẫu có thể nhập tiến độ Quick Delivery từ hai file `miami-mission-*.dat` cũ. Khi thấy **RAM** dưới minimap, tiến độ đang nằm trong phiên chơi hiện tại.

Nhân vật bắt đầu với 100 máu và khẩu Beretta có 12 viên. HUD hiện số đạn trong băng và số đạn dự trữ của khẩu đang cầm, ví dụ `12/0`. Lựu đạn và Molotov hiện số món còn lại. Mỗi phát hoặc mỗi lần ném trừ một đơn vị, kể cả khi hụt. Chạm bộ đếm để nạp khi còn đạn dự trữ. Bấm **A** khi băng rỗng cũng bắt đầu nạp. Đổi vũ khí hoặc lên xe giữa chừng hủy thao tác nạp.

Kho hỗ trợ Beretta, AK47, Uzi, shotgun, súng bắn tỉa, súng phun lửa, lựu đạn, Molotov và RPG. Đi bộ tới vật phẩm để nhặt. Nhặt mẫu đã sở hữu bổ sung đạn riêng của mẫu đó, với tối đa 99 đạn dự trữ hoặc 99 vật ném mỗi loại. Giữ **A** để bắn liên tục bằng AK47, Uzi hoặc súng phun lửa. Shotgun và súng phun lửa có vùng tác động hình quạt. Lựu đạn, Molotov và RPG có vật phóng di chuyển trong cảnh.

Hộp cứu thương hồi tối đa 50 máu. Trên minimap, **A** là điểm vũ khí gần nhất, **+** là điểm cứu thương gần nhất và biểu tượng tim đánh dấu bệnh viện. Vật phẩm xuất hiện lại theo thời gian trong dữ liệu gốc. Khi hồi sinh ở bệnh viện, máu trở về 100, truy nã về 0 và kho vũ khí được giữ trong phiên chơi. Ngoài nhiệm vụ, **START** đặt lại kho về Beretta và đưa người chơi về điểm xuất phát.

Minimap hiển thị ảnh màu từ `minimap_map.bmp`, căn theo tọa độ bản đồ 3D và giữ hướng bắc ở phía trên. Mũi tên chỉ hướng nhân vật, vòng ngắm đánh dấu NPC đang khóa và chấm đỏ đánh dấu xe cảnh sát. Thanh máu, biểu tượng tim, số đạn, biểu tượng vũ khí, huy hiệu truy nã và khung bản đồ lấy từ atlas `huds.bmp` theo ô sprite trong `huds.bsprite`. Đường chân trời ở đầu HUD lấy từ `backgroundtex.tga`.

Cờ hồng nhiệm vụ dùng module 38 từ atlas HUD gốc. Mũi tên mục tiêu dùng model và texture checkpoint gốc, với màu riêng và cùng ngân sách tam giác. Định nghĩa chiến dịch nằm trong `nitro:/missions/campaign.bin`.

Cướp xe hoặc dùng vũ khí trúng NPC làm tăng mức truy nã. Có tối đa một xe truy đuổi ở mức 1, hai ở mức 2 và tăng đến năm ở mức 5. Xe tăng viện nhập cuộc khi hệ thống tìm được chỗ trống trên đường gần người chơi. Các xe dùng mạng làn, tránh xe dân sự và tránh nhau. Đến mức 5, trực thăng cảnh sát bám từ trên cao và điều chỉnh độ cao khi qua địa hình. Các xe hiện thành chấm đỏ trên minimap, còn trực thăng hiện chữ **H**. Truy nã hết sau 720 khung liên tục mất dấu. Ngoài nhiệm vụ, **START** đặt lại truy nã và kho vũ khí.

Xe tuần tra dùng model và texture gốc từ `models/police.bin`. Từ 4 sao, SWAT tăng viện bằng SUV `car_suv_cop` với model và texture gốc trong `roster/models.bin`. Đội tuần tra đã vào cuộc giữ xe và vũ khí đang dùng. Trực thăng dùng mẫu `heli_police` trong cùng kho model và quay cánh quạt theo chuyển động.

Ở **5 sao**, trực thăng có thể hạ thấp và treo trên đoạn đường khô ráo có dữ liệu va chạm đang tải. Mỗi đợt thả lần lượt hai lính SWAT, một người dùng Uzi và một người dùng shotgun. Sau khi đáp, họ truy đuổi trên bộ và có thể bị khóa bằng **Y** như lính SWAT khác. Trực thăng tiếp tục bám đuổi sau khi thả xong. Hệ thống giới hạn một tổ đổ bộ còn hoạt động tại một thời điểm.

Trực thăng, SWAT và vũ khí dùng model và texture gốc. Tư thế trượt dây lấy từ `fl__player__jumpdown_idle` và động tác đáp đất lấy từ `fo__player__jumpdown_land` trong `anim_ingame.bdae`. Công cụ build chỉnh vị trí tay phải cho khớp dây và đóng gói hoạt ảnh vào `nitro:/roster/models.bin`. Dây dùng hai tam giác. Trực thăng và lính khi đang thả dây dùng LOD và tính chung vào ngân sách **1.560 tam giác gửi vẽ mỗi khung**.

Ở **5 sao**, xoay nhân vật về phía trực thăng cảnh sát và bấm **Y** để khóa, bấm lại để nhả. Súng chỉ gây sát thương nếu mục tiêu trong tầm và đường bắn thông thoáng. Nhân vật dùng tư thế ngắm lên gốc ở các nhóm súng có động tác này. Khi bị hạ, trực thăng mất khóa, dừng thả lính và rơi xuống mặt va chạm của ô bản đồ hiện tại. Lửa và khói tại điểm va chạm dùng `fire.tga` và `smoke.tga` gốc trong `nitro:/models/weapon-fire.bin`. Hiệu ứng dùng tối đa tám tam giác mỗi khung. Lính đã tiếp đất tiếp tục truy đuổi nếu còn sống. Truy nã giữ nguyên mức.

Khi trực thăng chạm đất, vụ nổ gây sát thương một lần trong bán kính **10 m**. Sát thương giảm theo khoảng cách 3D và tường cản vụ nổ. Nhân vật, người đi bộ, tài xế, cảnh sát và SWAT có thể mất máu. Mất hết máu đưa nhân vật về bệnh viện Downtown. Ô tô, xe máy, xe truy đuổi và SUV ở chốt giảm độ bền và sẫm màu theo mức hư hại. Xe chạy chậm lại khi hư hại và ngừng chạy ở **0%**. Khi đang lái, màn hình dưới hiện tốc độ và độ bền. Xe đã hỏng vẫn là vật cản cho đến khi rời khỏi vùng hoạt động.

Xe bốc khói khi còn **30% độ bền** trở xuống. Ở **0%**, xe dừng và cháy trong **90 khung mô phỏng** rồi phát nổ. Khi đang ngồi trên xe cháy, bấm **X** để thoát. Vụ nổ xe gây sát thương một lần cho nhân vật, NPC và xe trong bán kính **8 m**, giảm dần theo khoảng cách và bị tường cản. Xe khác về 0% sẽ cháy theo thời gian riêng của nó, tạo thành chuỗi nổ. Va chạm mạnh khi lái, RPG, lựu đạn và Molotov cũng làm giảm độ bền xe.

Xe cháy và nổ dùng model xe gốc và texture `fire.tga`, `smoke.tga` trong NitroFS. Khói, lửa và vụ nổ xe dùng tối đa **48 tam giác mỗi khung** trong ngân sách vẽ chung của cả cảnh.

Mức **4 sao** có tối đa một chốt, mức **5 sao** có tối đa hai. Một chốt gồm hai SUV chắn hai làn trên nhánh dẫn vào giao lộ và hiện chữ **X** đỏ trên minimap. Hệ thống chỉ đặt chốt ở điểm có dữ liệu va chạm đã tải và còn đủ chỗ trống. Xe dân sự và xe cảnh sát tính chốt vào vật cản trên đường, còn xe người chơi va chạm nếu lao vào. Chốt rời khỏi vùng hoạt động khi người chơi đi xa và được dọn khi hết truy nã.

Vị trí chốt nằm trong `nitro:/city/roadblocks.bin`. Công cụ build chọn marker `SpawnRoadBlock_*` từ `sidemission.gmap` nếu vừa với bố cục giao lộ. Những chốt còn lại lấy vị trí theo mạng làn và va chạm trên bản đồ. Xe chốt dùng LOD và được ưu tiên vẽ trong tầm camera trong cùng ngân sách tam giác với bản đồ, người chơi và xe truy đuổi.

Khi người chơi đến gần chốt ở mức **4–5 sao**, một lính SWAT từ mỗi SUV xuống nếu cửa xe có chỗ trống. Họ đứng cạnh xe và dùng shotgun hoặc Uzi khi người chơi vào tầm và đường ngắm thông thoáng. Bị trúng đạn sẽ giảm máu như khi bị đội truy đuổi bắn. **Y** khóa lính gác như các mục tiêu đi bộ khác. Khi bị hạ, mỗi lính rơi đúng khẩu đang cầm và số đạn còn lại. Lính gác dùng chung model, texture, động tác xuống xe và tư thế ngắm gốc của SWAT trong `nitro:/roster/models.bin`. Cảnh ưu tiên SUV ở gần và lính gác trong tầm camera qua cùng bộ đếm tam giác.

Khi xe áp sát và có chỗ đứng an toàn, cảnh sát có thể xuống xe, đi bộ và ngắm bắn. Có tối đa ba cảnh sát xuống xe cùng lúc. Đạn trúng làm giảm máu. Tường cản đường bắn. Người chơi có thể khóa và đánh trả cảnh sát bằng các nút chiến đấu hiện có. Model cảnh sát, Beretta, tư thế ngắm và động tác xuống xe lấy từ dữ liệu gốc. Điểm hồi sinh của prototype dùng cụm xe cứu thương và nhân viên y tế của cảnh Downtown gốc, đặt trong `nitro:/city/hospital.bin`.

Cảnh sát tuần tra ở mức 1–3 dùng Beretta và mang 24 viên. Từ mức 4, SWAT tăng viện luân phiên mang shotgun với 16 viên hoặc Uzi với 64 viên. Shotgun bắn chậm, mạnh ở gần và dùng tư thế ngắm hai tay. Uzi bắn từng loạt ba viên khi còn đủ đạn. Cảnh sát giữ nguyên khẩu đã mang khi mức truy nã thay đổi.

Khi bị hạ, cảnh sát hoặc SWAT làm rơi khẩu súng họ đang dùng cùng số đạn chưa bắn. Đi bộ đến khẩu súng để nhặt. Vũ khí mới được trang bị ngay. Với khẩu đã sở hữu, đạn vào kho dự trữ đúng loại và có thể nạp bằng số đạn trên HUD. Khi kho chỉ còn chỗ cho một phần, số đạn thừa vẫn ở trên mặt đất. Đồ rơi tồn tại tối đa 45 giây chơi, với tối đa 12 món đang rơi. Model, texture, tư thế ngắm và động tác ngã dùng asset gốc trong NitroFS.

Taxi dân sự bám làn bên phải và giảm tốc khi rẽ. Khi hai taxi tới cùng giao lộ, xe vào trước giữ quyền đi cho tới khi rời vùng giao lộ. Taxi cũng kiểm tra khoảng cách với xe cảnh sát trước khi tiến. Xe cảnh sát tìm lộ trình qua cùng mạng làn, thử chọn nhánh khác nếu đường phía trước bị chặn và kiểm tra khoảng trống trước khi lách qua xe chắn cùng làn. Khi điểm va chạm dưới thân xe ở ô đang tải, cảnh sát chờ dữ liệu rồi tiếp tục với cùng chiếc xe và lộ trình.

Mạng làn nằm trong `nitro:/city/roads.bin`. Công cụ build lấy tim đường từ `minimap_map.bmp` gốc, căn theo tọa độ bản đồ và kiểm tra từng chiều với mặt đường cùng va chạm trong `near.bin`. Dữ liệu làn dùng cho AI, còn taxi và xe cảnh sát dùng model và texture gốc đã nhúng trong NitroFS.

Tìm xe máy tại các vị trí đỗ, đến gần và bấm **X** để lên. D-pad lên tăng ga, xuống phanh rồi lùi chậm, trái/phải đánh lái. Bấm **X** lần nữa để đỗ xe và xuống.

Trực thăng xuất hiện trên các bãi đáp có marker gốc. **B** và **Y** điều khiển độ cao khi đang lái. Hạ xuống mặt bằng đủ phẳng rồi bấm **X** để ra ngoài.

Bơi tới thuyền ở các điểm neo ven biển hoặc trong đầm lầy và bấm **X** để lên xuống.

Cảnh gần dùng lưới từ `miami.bdae`, cảnh xa dùng lưới và atlas từ `miami_lod.bdae`. Lưới 30 × 27 ô 64 m bao phủ khoảng 1,92 × 1,73 km. ROM ưu tiên đọc các ô NitroFS quanh nhân vật hoặc phương tiện đang điều khiển, tối đa 8 KiB một lượt. Cache giữ tối đa 24 ô chi tiết và 80 ô LOD. Cảnh trên cao ưu tiên LOD để giữ hình dáng các khu phố ở xa. Trực thăng kiểm tra địa hình và chướng ngại quanh thân cùng cánh quạt khi di chuyển. Mặt biển lấy từ `ocean_lo.bdae`, mặt nước đầm lầy và ao từ `miami_water.bdae`.

Các lệnh vẽ dùng tọa độ cục bộ theo ô. Khi đổi ô, camera và đối tượng vẫn bám tọa độ toàn bản đồ. Giới hạn gửi là 1.560 tam giác mỗi frame, tính cả nhân vật và các phương tiện. HUD và minimap dùng bộ hiển thị 2D của màn hình dưới. Góc nhìn ít hình học có thể xuống dưới 1.200 tam giác.

| Nút | Đi bộ | Lái taxi, xe máy hoặc thuyền | Trực thăng |
| --- | --- | --- | --- |
| D-pad lên / xuống | Đi tới / lùi | Ga / phanh rồi lùi | Bay tới / lùi |
| D-pad trái / phải | Xoay hướng | Đánh lái | Xoay hướng |
| L / R | Đi ngang | | |
| B | Giữ khi di chuyển để chạy | | Nâng độ cao |
| Y | Khóa hoặc hủy khóa mục tiêu | | Hạ độ cao |
| A | Đấm, bắn hoặc ném theo vũ khí | | |
| L + R | Nhảy | | |
| X | Lên phương tiện ở gần | Xuống xe hoặc xuống nước | Xuống sau khi hạ cánh |
| START | Quay về điểm xuất phát | Quay về điểm xuất phát | Quay về điểm xuất phát |
| SELECT | Mở trình xem nhân vật | Mở trình xem nhân vật | Mở trình xem nhân vật |
| Chạm icon vũ khí | Đổi giữa các vũ khí đã nhặt và tay không | Đổi vũ khí | Đổi vũ khí |
| Chạm bộ đếm đạn | Nạp khẩu đang cầm | | |

Trong nước, dùng D-pad để tiến, lùi và đổi hướng. Giữ B để tăng tốc bơi. L và R vẫn di chuyển ngang. Nhân vật dùng animation bơi, đạp nước, trèo bờ và ngồi lái thuyền từ `anim_ingame.bdae`. Thân thuyền 109 tam giác lấy từ `boat_speedboat_cigar_lo.bdae` và dùng vùng texture gốc trong `car_texture_d.tga`.

Trực thăng dùng 292 tam giác gốc từ `heli_news.bdae`, gồm thân, cánh quạt chính và cánh quạt đuôi. Vùng texture lấy từ atlas gốc `car_texture_d.tga`.

Xe máy địa hình dùng 285 tam giác gốc từ `bike_dirt_lo.bdae` và vùng texture từ atlas `car_poor_texture_d.tga`. Hai bánh quay theo chuyển động. Bánh trước xoay theo nút lái, còn thân xe và người lái nghiêng trong cua. Tư thế lái và animation lùi lấy từ `anim_ingame.bdae`.

Taxi dùng thân xe, bánh và điểm đặt bánh từ `car_taxi_lo.bdae` cùng texture trong `car_texture_d.tga` và `car_poor_texture_d.tga`. Hai mẫu NPC từ `char_civ_man.bdae` và `char_civ_woman.bdae` dùng texture từ `char_all.tga`. Các tư thế đi, đứng, phản ứng khi trúng đòn, ngồi lái và ngắm lấy từ `anim_ingame.bdae`.

Hộp cứu thương dùng 12 tam giác từ `col_health_crate.bdae`. Mỗi vũ khí dùng chung model và texture gốc khi nằm trên bản đồ và khi được cầm. Tư thế ngắm, nạp đạn theo nhóm và động tác ném lấy từ `anim_ingame.bdae`. Hiệu ứng nổ dùng texture `fire.tga` gốc. Model vũ khí, vật phóng và hiệu ứng đều tính vào ngân sách 3D.

Mỗi mũi tên checkpoint dùng mesh biểu tượng 38 tam giác từ `checkpoint_arrow.bdae` cùng texture gốc trong `prop_gun_col.tga`. Dữ liệu đã chuyển đổi nằm trong `nitro:/models/checkpoint.bin`. Có tối đa hai mũi tên được vẽ mỗi khung hình.

Xe cảnh sát dùng thân xe, bánh và điểm đặt bánh từ `car_police_rich_lo.bdae`. Texture thân và bánh lấy từ hai atlas gốc `car_texture_d.tga` và `car_poor_texture_d.tga`. Xe dùng 305 tam giác ở gần và 158 tam giác ở xa. Cả hai mức đều tính vào ngân sách vẽ chung.

## Soạn nội dung nhiệm vụ

`missions/campaign.json` có ba nhiệm vụ mẫu nối tiếp nhau. Để thay chiến dịch theo từng bản build, đặt `campaign.json` cạnh `miami.bdae` trong ZIP. Công cụ đọc trường `version: 1`, danh sách `missions` theo thứ tự và đóng gói tối đa 512 nhiệm vụ hoặc 4.096 chặng.

- Mỗi nhiệm vụ có `id` riêng, `title`, `start` và mảng `objectives`.
- `reach` yêu cầu tới `target`. Dùng `travel` để yêu cầu đi bộ hoặc dùng loại xe cụ thể.
- `board` chờ người chơi lên phương tiện trong `travel`. Có thể giới hạn vị trí lên xe bằng `target`.
- `evade` chờ người chơi đạt `minimumWanted` rồi thoát truy nã.
- `start` và `target` nhận `{"checkpoint": 2}` hoặc tọa độ nội bộ bằng centimet, ví dụ `{"x": 5320, "y": -2670, "height": 0, "radius": 250}`. Các checkpoint mẫu có số 1–7.
- `travel` nhận `any`, `foot`, `taxi`, `bike`, `boat` hoặc `helicopter`. `seconds: 0` cho phép chơi chặng không giới hạn thời gian. Tên và gợi ý trong game dùng ký tự ASCII để vừa font HUD.
- Các kịch bản `.pyarray` và cutscene của game gốc cần trình thông dịch riêng. Bản hiện tại chạy chiến dịch JSON.

## Build cục bộ

Cần devkitPro với nhóm công cụ `nds-dev`, GNU Make 4.3 trở lên, Node.js 22 và Python 3. Chạy từ thư mục mã nguồn trong shell devkitPro.

```sh
python tools/unpack-data.py /duong-dan/Gangstar-Miami-Vindication-Data.zip data
node tools/prepare-assets.cjs data
make CITY_ASSETS=data
```

Nếu ZIP có `campaign.json` cạnh bản đồ, dùng `make CITY_ASSETS=data MISSION_DATA=data/campaign.json`. ROM cục bộ có tên `miami-dsi.nds`. Các file nguồn của map, model và texture được lấy từ data người dùng cấp khi build.

Có thể thử luồng gửi dữ liệu tới GitHub với API mô phỏng qua `node --test tests/builder.test.cjs`. [GitHub workflow dispatch](https://docs.github.com/en/rest/actions/workflows#create-a-workflow-dispatch-event) · [GitHub release assets](https://docs.github.com/en/rest/releases/assets) · [devkitPro Docker](https://hub.docker.com/r/devkitpro/devkitarm/tags)
