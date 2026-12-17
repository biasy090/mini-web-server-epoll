// 页面加载提示
document.addEventListener('DOMContentLoaded', function(){
    console.log("BEN电子专业博客页面加载完成");
    console.log("当前服务：C语言手写Linux Web Server");
});

// 导航栏点击高亮自动刷新（简易交互）
const navLinks = document.querySelectorAll(".nav-bar a");
navLinks.forEach(link=>{
    link.onclick = function(){
        navLinks.forEach(item=>item.classList.remove("active"));
        this.classList.add("active");
    }
})

// 卡片悬浮轻微动效
const cards = document.querySelectorAll(".intro-card, .article-card, .skill-item");
cards.forEach(card=>{
    card.onmouseenter = ()=>{
        card.style.transform = "translateY(-3px)";
        card.style.transition = "all 0.25s ease";
        card.style.boxShadow = "0 4px 16px rgba(0,0,0,0.09)";
    }
    card.onmouseleave = ()=>{
        card.style.transform = "translateY(0)";
        card.style.boxShadow = "0 2px 12px rgba(0,0,0.06)";
    }
})
