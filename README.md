# بوت الرول

يعطي كل شخص يدخل سيرفرك رول تختاره، أول ما يدخل. يشتغل على خطة كلاودفلير المجانية وما يحتاج كمبيوتر.

1. من https://discord.com/developers/applications اضغط **New Application** واختر اسم البوت وصورته.
2. من صفحة **Bot** شغل **Server Members Intent** واحفظ، وبعدها اضغط **Reset Token** وانسخ التوكن. التوكن سري، لا ترسله لأحد.
3. اضغط الزر وسجل دخولك. حط التوكن في `DISCORD_TOKEN` واسم الرول في `ROLE`.

   [![Deploy to Cloudflare](https://deploy.workers.cloudflare.com/button)](https://deploy.workers.cloudflare.com/?url=https://github.com/aliiiaaa324-arch/gta-6/tree/discord-bot)

4. افتح رابط البوت (ينتهي بـ `workers.dev`) واضغط **أضف البوت لسيرفرك**.
5. من **Server Settings** ثم **Roles** اسحب رول البوت فوق الرول اللي يعطيه.

بعد دقيقة لازم يطلع في رابط البوت «البوت شغال». إذا ناقص شي، الصفحة نفسها تقول لك وشو.

- الأعضاء اللي كانوا في السيرفر قبل البوت ما يتغير عليهم شي.
- إذا السيرفر فيه قوانين لازم يوافق عليها العضو، ياخذ الرول بعد ما يوافق.
- البوتات ما تاخذ الرول.

`npm install && npm test` يختبر البوت على ديسكورد وهمي في الجهاز.
